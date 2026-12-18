#external
#Server
import asyncio
import ipaddress
import json
import logging
import os
import re
import sqlite3
import subprocess
import sys
from urllib.parse import urlsplit

from fastapi import FastAPI, HTTPException, Request
from fastapi.responses import FileResponse
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, conint
from starlette.concurrency import run_in_threadpool
import uvicorn
#System
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from sys_intel.get_sys_info import Dashboard
from controller import check_client as CPP_CHECK_CLIENT
from ai.ai_queue import AIQueueFullError, AIRequestQueue


LOGGER = logging.getLogger(__name__)
WEBDIR = ROOT / "web"

app = FastAPI()

app.mount("/web", StaticFiles(directory=str(WEBDIR), html=True), name="web")

#################################
# DB anbindung
################################
from data.get_data import Database, get_database_path
DATABASE_PATH = get_database_path()
COMMON_DOCKER = Database(str(DATABASE_PATH), "database_deamon")
ERROR_DOCKER = Database(str(DATABASE_PATH), "database_deamon_errors")
AI_QUEUE = AIRequestQueue(max_pending=int(os.environ.get("AI_QUEUE_MAX_PENDING", "10")))


class ImportanceUpdate(BaseModel):
    importance: conint(strict=True, ge=0, le=5)

#########################################################
#Frontend
#########################################################
# pages
@app.get("/")
async def main_monitor():
    file_name = "index.html" 
    direction = WEBDIR / file_name
    if not direction.exists():
        return HTTPException(status_code=404, detail=f"File {file_name} not found")
    return FileResponse(str(direction))

@app.get("/general")
async def general_monitor():
    direction = WEBDIR / "general.html"
    if not direction.exists():
        raise HTTPException(status_code=404, detail="File general.html not found")
    return FileResponse(str(direction))

# Intel-getter
@app.get("/load_all_servers")
async def get_all_servers() -> dict[str, list[dict]]:
    return COMMON_DOCKER.get_docker_container_data()

@app.get("/load_sys_info")
async def get_sys_info() -> dict:
    return Dashboard().get_all_data()


@app.put("/containers/{container_id}/importance")
async def update_container_importance(container_id: int, update: ImportanceUpdate, request: Request) -> dict[str, int]:
    _require_same_origin_request(request)
    try:
        updated = await run_in_threadpool(COMMON_DOCKER.set_importance, container_id, update.importance)
    except (OSError, RuntimeError, ValueError, sqlite3.Error) as error:
        raise HTTPException(status_code=503, detail="Container importance could not be saved") from error
    if not updated:
        raise HTTPException(status_code=404, detail="Container was not found in the inventory")
    return {"id": container_id, "importance": update.importance}


@app.get("/ai/queue")
async def get_ai_queue_status() -> dict[str, int | bool]:
    return AI_QUEUE.status()

# setter
def set_all_servers():
    dict_return = COMMON_DOCKER.get_data_from_database("*")
    names = dict_return["data"]
    return names


SAME_ORIGIN_REQUIRED = "Same-origin browser access is required for this action"
LOCAL_ACCESS_REQUIRED = (
    "Local same-origin access is required for this action; "
    "add your client address to LOGWATCH_ADMIN_NETWORKS to allow it"
)


def _require_same_origin_request(request: Request):
    host = request.headers.get("host", "")
    origin = request.headers.get("origin", "")
    try:
        parsed_origin = urlsplit(origin)
        _ = parsed_origin.port
    except ValueError as error:
        raise HTTPException(status_code=403, detail=SAME_ORIGIN_REQUIRED) from error

    if not (
        host
        and origin
        and parsed_origin.scheme in ("http", "https")
        and parsed_origin.netloc.casefold() == host.casefold()
        and parsed_origin.path in ("", "/")
        and not parsed_origin.username
        and not parsed_origin.password
        and not parsed_origin.query
        and not parsed_origin.fragment
    ):
        raise HTTPException(status_code=403, detail=SAME_ORIGIN_REQUIRED)
    return parsed_origin


def _admin_networks() -> list[ipaddress.IPv4Network | ipaddress.IPv6Network]:
    networks = []
    for entry in os.environ.get("LOGWATCH_ADMIN_NETWORKS", "").split(","):
        entry = entry.strip()
        if not entry:
            continue
        try:
            networks.append(ipaddress.ip_network(entry, strict=False))
        except ValueError:
            LOGGER.warning("Ignoring invalid LOGWATCH_ADMIN_NETWORKS entry: %s", entry)
    return networks


def _client_address(request: Request) -> ipaddress.IPv4Address | ipaddress.IPv6Address | None:
    client = request.client
    if client is None:
        return None
    try:
        address = ipaddress.ip_address(client.host)
    except ValueError:
        return None
    if isinstance(address, ipaddress.IPv6Address) and address.ipv4_mapped is not None:
        return address.ipv4_mapped
    return address


def _require_local_browser_request(request: Request) -> None:
    try:
        parsed_origin = _require_same_origin_request(request)
    except HTTPException as error:
        raise HTTPException(status_code=403, detail=LOCAL_ACCESS_REQUIRED) from error

    client_address = _client_address(request)
    origin_host = parsed_origin.hostname
    try:
        origin_is_local = origin_host == "localhost" or (
            origin_host is not None and ipaddress.ip_address(origin_host).is_loopback
        )
    except ValueError:
        origin_is_local = False

    client_is_local = client_address is not None and client_address.is_loopback and origin_is_local
    client_is_trusted = client_address is not None and any(
        client_address in network for network in _admin_networks()
    )
    if not (client_is_local or client_is_trusted):
        LOGGER.warning("Rejected local-only action from client %s", client_address)
        raise HTTPException(status_code=403, detail=LOCAL_ACCESS_REQUIRED)


def _git_pull_repository() -> dict[str, str]:
    environment = os.environ.copy()
    environment["GIT_TERMINAL_PROMPT"] = "0"
    environment["GCM_INTERACTIVE"] = "Never"

    try:
        status = subprocess.run(
            ["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=normal"],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
            env=environment,
        )
        if status.returncode != 0:
            raise HTTPException(status_code=503, detail="The project repository could not be checked")
        if status.stdout.strip():
            raise HTTPException(
                status_code=409,
                detail="Git pull cancelled: commit or remove local changes before pulling",
            )

        result = subprocess.run(
            ["git", "-C", str(ROOT), "pull", "--ff-only"],
            capture_output=True,
            text=True,
            timeout=60,
            check=False,
            env=environment,
        )
    except FileNotFoundError as error:
        raise HTTPException(status_code=503, detail="Git is not installed or is not available on PATH") from error
    except subprocess.TimeoutExpired as error:
        raise HTTPException(status_code=504, detail="Git pull timed out") from error

    if result.returncode != 0:
        detail = (result.stderr or result.stdout or "Git pull failed").strip()[:500]
        raise HTTPException(status_code=502, detail=f"Git pull failed: {detail}")
    return {"status": "updated", "message": result.stdout.strip() or "Repository is already up to date"}


def _restart_docker_container(container_id: int) -> dict[str, str | int]:
    if isinstance(container_id, bool) or not isinstance(container_id, int) or container_id <= 0:
        raise HTTPException(status_code=400, detail="Container id must be a positive integer")

    try:
        records = COMMON_DOCKER.get_data_from_database(["id", "name", "status"], "id", str(container_id))
    except (OSError, RuntimeError, ValueError) as error:
        raise HTTPException(status_code=503, detail="Container inventory is unavailable") from error

    containers = records.get("data", []) if isinstance(records, dict) else []
    if len(containers) != 1 or containers[0].get("id") != container_id:
        raise HTTPException(status_code=404, detail="Container was not found in the inventory")

    container = containers[0]
    name = container.get("name")
    if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", name):
        raise HTTPException(status_code=409, detail="The stored Docker container name is invalid")
    if str(container.get("status", "")).casefold() == "not_found":
        raise HTTPException(status_code=409, detail="Container is no longer present in Docker")

    try:
        result = subprocess.run(
            ["docker", "restart", "--time=10", name],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
    except FileNotFoundError as error:
        raise HTTPException(status_code=503, detail="Docker CLI is not installed or is not available on PATH") from error
    except subprocess.TimeoutExpired as error:
        raise HTTPException(status_code=504, detail="Docker container restart timed out") from error

    if result.returncode != 0:
        detail = (result.stderr or result.stdout or "Docker restart failed").strip()[:500]
        raise HTTPException(status_code=502, detail=f"Docker restart failed: {detail}")
    return {"id": container_id, "name": name, "message": f"Container {name} restarted successfully"}


@app.post("/actions/git/pull")
async def pull_repository(request: Request) -> dict[str, str]:
    _require_local_browser_request(request)
    return await run_in_threadpool(_git_pull_repository)


@app.post("/actions/containers/{container_id}/restart")
async def restart_container(container_id: int, request: Request) -> dict[str, str | int]:
    _require_local_browser_request(request)
    return await run_in_threadpool(_restart_docker_container, container_id)

##########################################################
#Backend
##########################################################





############################################################
# Connection to secound cpp-Server
############################################################

#cpp Befahlsaufrufe
@app.get("/server_status/basic/reqeust_type_1")
@app.post("/server_status/basic/request_type_1")
async def request_type_1():
    results = CPP_CHECK_CLIENT.reqeust_type_1()
    if any(not result.get("ok") for result in results):
        raise HTTPException(status_code=502, detail={"results": results})
    return {"results": results}

@app.api_route("/server_status/basic/request_type_2", methods=["GET", "POST"])
async def request_type_2():
    result = CPP_CHECK_CLIENT.reqeust_type_2()
    if not result.get("ok"):
        raise HTTPException(status_code=502, detail=result)
    return result


def _read_error_context(container_id: int) -> dict[str, str]:
    stored = ERROR_DOCKER.get_data_from_database("error_messages", "id", str(container_id)).get("data", [])
    if not stored:
        return {}
    if len(stored) != 1 or not isinstance(stored[0].get("error_messages"), str):
        raise ValueError("Stored Docker error data is invalid")
    errors = json.loads(stored[0]["error_messages"])
    if not isinstance(errors, dict) or not all(isinstance(line, str) for line in errors.values()):
        raise ValueError("Stored Docker error data must be a mapping of lines")
    return errors


def _log_ai_assessment_failure(error: Exception) -> None:
    configured_provider = os.environ.get("AI_PROVIDER", "gemini").strip().lower()
    provider = configured_provider if configured_provider in ("gemini", "ollama") else "invalid"
    detail = str(error)
    for setting in ("GEMINI_API_KEY", "OLLAMA_BASE_URL"):
        secret = os.environ.get(setting)
        if secret:
            detail = detail.replace(secret, "[redacted]")
    LOGGER.error(
        "AI error assessment failed (provider=%s, error_type=%s, detail=%s)",
        provider,
        type(error).__name__,
        detail,
    )


@app.post("/server_status/basic/request_type_1/{container_id}")
async def request_container_type_1(container_id: int):
    try:
        result = await run_in_threadpool(CPP_CHECK_CLIENT.request_container_check, container_id)
    except (OSError, RuntimeError, ValueError) as error:
        raise HTTPException(status_code=502, detail=f"Container check failed: {error}") from error

    if result["return_code"] == 0:
        return {"id": container_id, "return_code": 0, "errors": {}, "assessment": None}

    try:
        error_context = _read_error_context(container_id)
        if not error_context:
            raise ValueError("The C++ server reported errors but stored no error context")
        assessment = await _queue_error_assessment(container_id, error_context)
    except HTTPException:
        raise
    except Exception as error:
        _log_ai_assessment_failure(error)
        raise HTTPException(
            status_code=502,
            detail="Error assessment failed; verify AI_PROVIDER and the selected provider configuration, then check server logs.",
        ) from error

    return {
        "id": container_id,
        "return_code": 1,
        "errors": error_context,
        "assessment": assessment,
    }

#cpp Answers
@app.post("/server_status/basic/answer_type_1/{id}/{return_code}")
async def answer_type_1(id: int, return_code: int):
    if return_code not in (0, 1):
        raise HTTPException(status_code=400, detail="Unknown container-check result")
    if return_code == 0:
        return {"id": id, "assessment": None, "solution": "No errors detected."}

    try:
        error_context = _read_error_context(id)
        if not error_context:
            raise ValueError("The C++ server reported errors but stored no error context")
        assessment = await _queue_error_assessment(id, error_context)
    except HTTPException:
        raise
    except Exception as error:
        _log_ai_assessment_failure(error)
        raise HTTPException(
            status_code=502,
            detail="Error assessment failed; verify AI_PROVIDER and the selected provider configuration, then check server logs.",
        ) from error
    return {"id": id, "assessment": assessment, "solution": assessment["summary"]}


def _send_ai_error_message(error_context: dict[str, str]) -> dict:
    import ai.ai_connect as AI

    return AI.send_error_message(error_context)


async def _queue_error_assessment(container_id: int, error_context: dict[str, str]) -> dict:
    context_key = json.dumps(error_context, sort_keys=True, separators=(",", ":"))
    try:
        future = AI_QUEUE.submit((container_id, context_key), _send_ai_error_message, error_context)
    except AIQueueFullError as error:
        raise HTTPException(status_code=503, detail=str(error)) from error
    return await asyncio.shield(asyncio.wrap_future(future))


@app.post("/server_status/basic/settings/get_total_server/{return_code}")
async def answer_type2(return_code: int) -> dict:
    return_code = int(return_code)
    match(return_code):
        case 0: 
            return {"status": "no_changes"}
        case 1:
            names = set_all_servers()
            return {"status": "updated", "names": names}
        case _:
            raise HTTPException(status_code=400, detail="Unknown inventory result code")



    


if __name__ == "__main__":
    print (WEBDIR / "index.html" )
    uvicorn.run(app,host="127.0.0.1",port=9000)
