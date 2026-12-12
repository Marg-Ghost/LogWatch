#external
#Server
import json

from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from fastapi.staticfiles import StaticFiles
import uvicorn
#System
import pathlib
from sys_intel.get_sys_info import Dashboard


ROOT = pathlib.Path(__file__).resolve().parent.parent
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

# setter
def set_all_servers():
    dict_return = COMMON_DOCKER.get_data_from_database("*")
    names = dict_return["data"]
    return names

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
    from check_client import reqeust_type_1
    results = reqeust_type_1()
    if any(not result.get("ok") for result in results):
        raise HTTPException(status_code=502, detail={"results": results})
    return {"results": results}

@app.api_route("/server_status/basic/request_type_2", methods=["GET", "POST"])
async def request_type_2():
    from check_client import reqeust_type_2
    result = reqeust_type_2()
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


@app.post("/server_status/basic/request_type_1/{container_id}")
async def request_container_type_1(container_id: int):
    from check_client import request_container_check

    try:
        result = request_container_check(container_id)
    except (OSError, RuntimeError, ValueError) as error:
        raise HTTPException(status_code=502, detail=f"Container check failed: {error}") from error

    if result["return_code"] == 0:
        return {"id": container_id, "return_code": 0, "errors": {}, "assessment": None}

    try:
        error_context = _read_error_context(container_id)
        if not error_context:
            raise ValueError("The C++ server reported errors but stored no error context")
        import ai.ai_connect as AI
        assessment = AI.send_error_message(error_context)
    except Exception as error:
        raise HTTPException(
            status_code=502,
            detail="Error assessment failed; verify Gemini configuration and check server logs.",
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

    import ai.ai_connect as AI
    try:
        error_context = _read_error_context(id)
        if not error_context:
            raise ValueError("The C++ server reported errors but stored no error context")
        assessment = AI.send_error_message(error_context)
    except Exception as error:
        raise HTTPException(
            status_code=502,
            detail="Error assessment failed; verify Gemini configuration and check server logs.",
        ) from error
    return {"id": id, "assessment": assessment, "solution": assessment["summary"]}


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
