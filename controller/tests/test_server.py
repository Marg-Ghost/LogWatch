import asyncio
import json
import pathlib
import subprocess
import sys
import unittest
from unittest.mock import patch

from fastapi import HTTPException
from fastapi.testclient import TestClient
from starlette.requests import Request
from ai.ai_queue import AIQueueFullError

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "controller"))

import server


def local_request(client_host="127.0.0.1", origin="http://127.0.0.1:9000", host="127.0.0.1:9000"):
    headers = [(b"host", host.encode("ascii"))]
    if origin is not None:
        headers.append((b"origin", origin.encode("ascii")))
    return Request({
        "type": "http",
        "method": "POST",
        "path": "/actions/test",
        "raw_path": b"/actions/test",
        "query_string": b"",
        "root_path": "",
        "http_version": "1.1",
        "scheme": "http",
        "server": ("127.0.0.1", 9000),
        "client": (client_host, 12345),
        "headers": headers,
    })


class ServerAssessmentTests(unittest.TestCase):
    def test_targeted_check_returns_one_assessment_for_the_saved_log_context(self):
        logs = {"1": "ERROR database timeout", "2": "FATAL startup"}
        assessment = {
            "severity_score": 8,
            "severity_label": "high",
            "summary": "Database unavailable",
            "root_causes": ["Database connection failed"],
            "recommended_actions": ["Check database health"],
            "confidence": 0.9,
        }
        with patch.object(server.CPP_CHECK_CLIENT, "request_container_check", return_value={"return_code": 1}) as check, \
                patch.object(server, "_read_error_context", return_value=logs), \
                patch("ai.ai_connect.send_error_message", return_value=assessment) as analyze:
            result = asyncio.run(server.request_container_type_1(42))

        check.assert_called_once_with(42)
        analyze.assert_called_once_with(logs)
        self.assertEqual(result["id"], 42)
        self.assertEqual(result["errors"], logs)
        self.assertEqual(result["assessment"], assessment)

    def test_clean_container_does_not_call_gemini(self):
        with patch.object(server.CPP_CHECK_CLIENT, "request_container_check", return_value={"return_code": 0}), \
                patch("ai.ai_connect.send_error_message") as analyze:
            result = asyncio.run(server.request_container_type_1(42))

        analyze.assert_not_called()
        self.assertEqual(result["errors"], {})
        self.assertIsNone(result["assessment"])

    def test_error_context_rejects_malformed_saved_data(self):
        with patch.object(server.ERROR_DOCKER, "get_data_from_database", return_value={
            "data": [{"error_messages": json.dumps(["not", "an object"])}]
        }):
            with self.assertRaisesRegex(ValueError, "mapping of lines"):
                server._read_error_context(42)

    def test_assessment_failure_message_covers_both_ai_providers(self):
        provider_error = RuntimeError("provider unavailable: secret-token-should-not-be-logged")
        with patch.object(server.CPP_CHECK_CLIENT, "request_container_check", return_value={"return_code": 1}), \
                patch.object(server, "_read_error_context", return_value={"1": "ERROR startup"}), \
                patch("ai.ai_connect.send_error_message", side_effect=provider_error), \
                patch.dict("os.environ", {
                    "AI_PROVIDER": "gemini",
                    "GEMINI_API_KEY": "secret-token-should-not-be-logged",
                }):
            with self.assertLogs(server.LOGGER, level="ERROR") as captured_logs:
                with self.assertRaises(HTTPException) as error:
                    asyncio.run(server.request_container_type_1(42))

        self.assertEqual(error.exception.status_code, 502)
        self.assertIn("AI_PROVIDER", error.exception.detail)
        log_output = "\n".join(captured_logs.output)
        self.assertIn("gemini", log_output)
        self.assertIn("RuntimeError", log_output)
        self.assertIn("provider unavailable", log_output)
        self.assertIn("[redacted]", log_output)
        self.assertNotIn("secret-token-should-not-be-logged", log_output)
        self.assertNotIn("secret-token-should-not-be-logged", error.exception.detail)

    def test_inventory_result_route_keeps_integer_status_handling(self):
        self.assertEqual(asyncio.run(server.answer_type2(0)), {"status": "no_changes"})

    def test_full_ai_queue_returns_service_unavailable(self):
        class FullQueue:
            def submit(self, *arguments, **options):
                raise AIQueueFullError("queue is full")

        with patch.object(server, "AI_QUEUE", FullQueue()), \
                patch.object(server.CPP_CHECK_CLIENT, "request_container_check", return_value={"return_code": 1}), \
                patch.object(server, "_read_error_context", return_value={"1": "ERROR startup"}):
            with self.assertRaises(HTTPException) as error:
                asyncio.run(server.request_container_type_1(42))

        self.assertEqual(error.exception.status_code, 503)
        self.assertIn("queue is full", error.exception.detail)


class ImportanceEndpointTests(unittest.TestCase):
    def test_importance_endpoint_saves_value(self):
        with patch.object(server.COMMON_DOCKER, "set_importance", return_value=True) as update, TestClient(
                server.app,
                base_url="http://127.0.0.1:9000",
                client=("127.0.0.1", 12345),
        ) as client:
            response = client.put(
                "/containers/42/importance",
                json={"importance": 5},
                headers={"origin": "http://127.0.0.1:9000"},
            )

        self.assertEqual(response.status_code, 200)
        self.assertEqual(response.json(), {"id": 42, "importance": 5})
        update.assert_called_once_with(42, 5)

    def test_importance_endpoint_rejects_out_of_range_and_boolean_values(self):
        with patch.object(server.COMMON_DOCKER, "set_importance") as update, TestClient(
                server.app,
                base_url="http://127.0.0.1:9000",
                client=("127.0.0.1", 12345),
        ) as client:
            invalid_range = client.put(
                "/containers/42/importance",
                json={"importance": 6},
                headers={"origin": "http://127.0.0.1:9000"},
            )
            invalid_type = client.put(
                "/containers/42/importance",
                json={"importance": True},
                headers={"origin": "http://127.0.0.1:9000"},
            )

        self.assertEqual(invalid_range.status_code, 422)
        self.assertEqual(invalid_type.status_code, 422)
        update.assert_not_called()

    def test_importance_endpoint_returns_not_found_for_unknown_container(self):
        with patch.object(server.COMMON_DOCKER, "set_importance", return_value=False), TestClient(
                server.app,
                base_url="http://127.0.0.1:9000",
                client=("127.0.0.1", 12345),
        ) as client:
            response = client.put(
                "/containers/999/importance",
                json={"importance": 2},
                headers={"origin": "http://127.0.0.1:9000"},
            )

        self.assertEqual(response.status_code, 404)

    def test_importance_endpoint_allows_same_origin_request_from_docker_bridge(self):
        with patch.object(server.COMMON_DOCKER, "set_importance", return_value=True) as update, TestClient(
                server.app,
                base_url="http://192.0.2.20:9000",
                client=("172.22.0.1", 12345),
        ) as client:
            response = client.put(
                "/containers/42/importance",
                json={"importance": 3},
                headers={"origin": "http://192.0.2.20:9000"},
            )

        self.assertEqual(response.status_code, 200)
        update.assert_called_once_with(42, 3)

    def test_importance_endpoint_rejects_cross_origin_request(self):
        with patch.object(server.COMMON_DOCKER, "set_importance") as update, TestClient(
                server.app,
                base_url="http://192.0.2.20:9000",
                client=("172.22.0.1", 12345),
        ) as client:
            foreign = client.put(
                "/containers/42/importance",
                json={"importance": 3},
                headers={"origin": "http://evil.example"},
            )
            missing = client.put("/containers/42/importance", json={"importance": 3})

        self.assertEqual(foreign.status_code, 403)
        self.assertEqual(missing.status_code, 403)
        update.assert_not_called()


class LocalActionsTests(unittest.TestCase):
    def test_local_same_origin_request_is_allowed(self):
        server._require_local_browser_request(local_request())

    def test_non_loopback_request_is_rejected(self):
        with self.assertRaises(HTTPException) as error:
            server._require_local_browser_request(local_request(client_host="192.0.2.10"))

        self.assertEqual(error.exception.status_code, 403)

    def test_cross_origin_request_is_rejected(self):
        with self.assertRaises(HTTPException) as error:
            server._require_local_browser_request(local_request(origin="http://localhost:9000"))

        self.assertEqual(error.exception.status_code, 403)

    def test_configured_admin_network_allows_same_origin_request(self):
        request = local_request(client_host="172.22.0.1", origin="http://192.0.2.20:9000", host="192.0.2.20:9000")
        with patch.dict("os.environ", {"LOGWATCH_ADMIN_NETWORKS": "invalid, 172.22.0.0/16"}):
            server._require_local_browser_request(request)

    def test_ipv4_mapped_client_matches_admin_network(self):
        request = local_request(client_host="::ffff:198.51.100.7", origin="http://192.0.2.20:9000", host="192.0.2.20:9000")
        with patch.dict("os.environ", {"LOGWATCH_ADMIN_NETWORKS": "198.51.100.7"}):
            server._require_local_browser_request(request)

    def test_unlisted_client_is_rejected_even_with_admin_networks(self):
        request = local_request(client_host="203.0.113.5", origin="http://192.0.2.20:9000", host="192.0.2.20:9000")
        with patch.dict("os.environ", {"LOGWATCH_ADMIN_NETWORKS": "172.22.0.0/16"}):
            with self.assertRaises(HTTPException) as error:
                server._require_local_browser_request(request)

        self.assertEqual(error.exception.status_code, 403)
        self.assertIn("LOGWATCH_ADMIN_NETWORKS", error.exception.detail)

    def test_admin_network_still_requires_same_origin(self):
        request = local_request(client_host="172.22.0.1", origin="http://evil.example", host="192.0.2.20:9000")
        with patch.dict("os.environ", {"LOGWATCH_ADMIN_NETWORKS": "172.22.0.0/16"}):
            with self.assertRaises(HTTPException) as error:
                server._require_local_browser_request(request)

        self.assertEqual(error.exception.status_code, 403)

    def test_malformed_origin_is_rejected(self):
        with self.assertRaises(HTTPException) as error:
            server._require_local_browser_request(local_request(origin="http://["))

        self.assertEqual(error.exception.status_code, 403)

    def test_same_origin_accepts_explicit_http_default_port(self):
        request = local_request(origin="http://192.0.2.20:80", host="192.0.2.20")

        server._require_same_origin_request(request)

    def test_same_origin_accepts_explicit_https_default_port(self):
        request = local_request(origin="https://192.0.2.20:443", host="192.0.2.20")
        request.scope["scheme"] = "https"

        server._require_same_origin_request(request)

    def test_same_origin_rejects_different_scheme(self):
        request = local_request(origin="https://127.0.0.1", host="127.0.0.1")

        with self.assertRaises(HTTPException) as error:
            server._require_same_origin_request(request)

        self.assertEqual(error.exception.status_code, 403)

    def test_git_pull_endpoint_is_removed(self):
        with TestClient(server.app) as client:
            response = client.post("/actions/git/pull")

        self.assertEqual(response.status_code, 404)

    def test_container_restart_endpoint_runs_restart_outside_event_loop(self):
        running_loop = []

        def restart(*arguments, **options):
            try:
                asyncio.get_running_loop()
            except RuntimeError:
                running_loop.append(False)
            else:
                running_loop.append(True)
            return subprocess.CompletedProcess(arguments, 0, stdout="api-service\n", stderr="")

        with patch.object(server.COMMON_DOCKER, "get_data_from_database", return_value={
                "data": [{"id": 42, "name": "api-service", "status": "running"}]
        }) as lookup, patch.object(server.subprocess, "run", side_effect=restart) as docker, TestClient(
                server.app,
                base_url="http://127.0.0.1:9000",
                client=("127.0.0.1", 12345),
        ) as client:
            response = client.post(
                "/actions/containers/42/restart",
                headers={"origin": "http://127.0.0.1:9000"},
            )

        self.assertEqual(response.status_code, 200)
        lookup.assert_called_once_with(["id", "name", "status"], "id", "42")
        docker.assert_called_once_with(
            ["docker", "restart", "--time=10", "api-service"],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        self.assertEqual(running_loop, [False])
        self.assertEqual(response.json()["name"], "api-service")


    def test_container_restart_resolves_id_and_uses_argument_list(self):
        completed = subprocess.CompletedProcess(["docker"], 0, stdout="api-service\n", stderr="")
        with patch.object(server.COMMON_DOCKER, "get_data_from_database", return_value={
            "data": [{"id": 42, "name": "api-service", "status": "running"}]
        }) as lookup, patch.object(server.subprocess, "run", return_value=completed) as run:
            result = server._restart_docker_container(42)

        lookup.assert_called_once_with(["id", "name", "status"], "id", "42")
        run.assert_called_once_with(
            ["docker", "restart", "--time=10", "api-service"],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        self.assertEqual(result["name"], "api-service")

    def test_container_restart_rejects_unknown_id_without_running_docker(self):
        with patch.object(server.COMMON_DOCKER, "get_data_from_database", return_value={"data": []}), \
                patch.object(server.subprocess, "run") as run:
            with self.assertRaises(HTTPException) as error:
                server._restart_docker_container(999)

        self.assertEqual(error.exception.status_code, 404)
        run.assert_not_called()

    def test_container_restart_rejects_unsafe_stored_name(self):
        with patch.object(server.COMMON_DOCKER, "get_data_from_database", return_value={
            "data": [{"id": 42, "name": "--help;whoami", "status": "running"}]
        }), patch.object(server.subprocess, "run") as run:
            with self.assertRaises(HTTPException) as error:
                server._restart_docker_container(42)

        self.assertEqual(error.exception.status_code, 409)
        run.assert_not_called()

    def test_container_restart_reports_docker_failure(self):
        failed = subprocess.CompletedProcess(["docker"], 1, stdout="", stderr="daemon unavailable")
        with patch.object(server.COMMON_DOCKER, "get_data_from_database", return_value={
            "data": [{"id": 42, "name": "api-service", "status": "running"}]
        }), patch.object(server.subprocess, "run", return_value=failed):
            with self.assertRaises(HTTPException) as error:
                server._restart_docker_container(42)

        self.assertEqual(error.exception.status_code, 502)


if __name__ == "__main__":
    unittest.main()