import json
import sqlite3
import tempfile
import unittest
from contextlib import redirect_stderr
from io import StringIO
from pathlib import Path
from unittest.mock import patch

from fastapi.testclient import TestClient

from controller import server as server_module
from controller.server import app
from data.get_data import Database
from data.help__init_db import init_database
from controller.check_client import reqeust_type_1, reqeust_type_2


class SharedDatabaseTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary_directory = tempfile.TemporaryDirectory(dir=Path(__file__).parent)
        self.database_path = Path(self.temporary_directory.name) / "Docker.db"
        init_database(self.database_path)

    def tearDown(self) -> None:
        self.temporary_directory.cleanup()

    def test_initializer_is_idempotent_and_preserves_rows(self) -> None:
        connection = sqlite3.connect(self.database_path)
        try:
            connection.execute(
                "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, ?, ?, ?)",
                ("existing", "running", 4, "container"),
            )
            connection.commit()
        finally:
            connection.close()

        init_database(self.database_path)

        connection = sqlite3.connect(self.database_path)
        try:
            rows = connection.execute("SELECT name, status FROM database_deamon").fetchall()
        finally:
            connection.close()
        self.assertEqual(rows, [("existing", "running")])

    def test_python_reader_uses_shared_schema_and_error_column(self) -> None:
        connection = sqlite3.connect(self.database_path)
        try:
            connection.execute(
                "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, ?, ?, ?)",
                ("web", "running", 3, "container"),
            )
            connection.execute(
                "INSERT INTO database_deamon_errors (id, error_messages) VALUES (?, ?)",
                (1, json.dumps({"1": "test error"})),
            )
            connection.commit()
        finally:
            connection.close()

        result = Database(str(self.database_path), "database_deamon").get_docker_container_data()

        self.assertEqual(result["data"][0]["name"], "web")
        self.assertEqual(result["data"][0]["errors"], {"1": "test error"})
        self.assertEqual(result["data"][0]["problems"], 1)

    def test_importance_updates_are_saved_and_containers_are_sorted_by_importance(self) -> None:
        connection = sqlite3.connect(self.database_path)
        try:
            connection.executemany(
                "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, ?, ?, ?)",
                [
                    ("z-low", "running", 1, "container"),
                    ("beta", "running", 4, "container"),
                    ("Alpha", "running", 4, "container"),
                ],
            )
            connection.commit()
        finally:
            connection.close()

        database = Database(str(self.database_path), "database_deamon")
        self.assertTrue(database.set_importance(1, 5))
        self.assertFalse(database.set_importance(999, 3))
        result = database.get_docker_container_data()

        self.assertEqual([container["name"] for container in result["data"]], ["z-low", "Alpha", "beta"])
        self.assertEqual(result["data"][0]["importance"], 5)

    def test_importance_endpoint_persists_to_sqlite_and_updates_inventory_order(self) -> None:
        connection = sqlite3.connect(self.database_path)
        try:
            connection.executemany(
                "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, ?, ?, ?)",
                [
                    ("lower-priority", "running", 1, "container"),
                    ("higher-priority", "running", 4, "container"),
                ],
            )
            connection.commit()
        finally:
            connection.close()

        previous_database = server_module.COMMON_DOCKER
        server_module.COMMON_DOCKER = Database(str(self.database_path), "database_deamon")
        try:
            with TestClient(app, base_url="http://127.0.0.1:9000") as client:
                response = client.put(
                    "/containers/1/importance",
                    json={"importance": 5},
                    headers={"origin": "http://127.0.0.1:9000"},
                )
                inventory = client.get("/load_all_servers")
        finally:
            server_module.COMMON_DOCKER = previous_database

        self.assertEqual(response.status_code, 200)
        self.assertEqual(response.json(), {"id": 1, "importance": 5})
        self.assertEqual(inventory.status_code, 200)
        self.assertEqual(
            [(item["name"], item["importance"]) for item in inventory.json()["data"]],
            [("lower-priority", 5), ("higher-priority", 4)],
        )

    def test_importance_rejects_values_outside_zero_to_five_and_booleans(self) -> None:
        database = Database(str(self.database_path), "database_deamon")

        for value in (-1, 6, True, 2.5):
            with self.subTest(value=value), self.assertRaises(ValueError):
                database.set_importance(1, value)

    def test_initializer_reports_sqlite_failures(self) -> None:
        missing_parent_path = Path(self.temporary_directory.name) / "missing" / "Docker.db"
        error_output = StringIO()
        with redirect_stderr(error_output), self.assertRaises(sqlite3.OperationalError):
            init_database(missing_parent_path)
        self.assertIn("Could not initialize database_deamon", error_output.getvalue())

    def test_reader_does_not_create_a_missing_database(self) -> None:
        missing_path = Path(self.temporary_directory.name) / "missing.db"
        with self.assertRaises(FileNotFoundError):
            Database(str(missing_path), "database_deamon").get_docker_container_data()
        self.assertFalse(missing_path.exists())

    def test_checker_type_1_reads_shared_database_and_orders_requests_by_importance(self) -> None:
        connection = sqlite3.connect(self.database_path)
        try:
            connection.executemany(
                "INSERT INTO database_deamon (name, status, importance, type) VALUES (?, ?, ?, ?)",
                [
                    ("low", "running", 2, "container"),
                    ("critical", "running", 5, "container"),
                    ("high", "running", 4, "container"),
                ],
            )
            connection.commit()
        finally:
            connection.close()

        requests = []

        def send_request(payload):
            requests.append(payload)
            return {"ok": True, **payload}

        with patch("data.get_data.get_database_path", return_value=self.database_path), \
                patch("controller.check_client._send_request", side_effect=send_request):
            results = reqeust_type_1()

        self.assertEqual(requests, [
            {"id": 2, "type": 1},
            {"id": 3, "type": 1},
            {"id": 1, "type": 1},
        ])
        self.assertEqual(results, [{"ok": True, **request} for request in requests])

    def test_checker_type_2_sends_inventory_refresh_request(self) -> None:
        with patch("controller.check_client._send_request", return_value={"ok": True, "type": 2}) as send_request:
            result = reqeust_type_2()

        send_request.assert_called_once_with({"id": 0, "type": 2})
        self.assertEqual(result, {"ok": True, "type": 2})

    def test_fastapi_starts_and_reads_the_initialized_database(self) -> None:
        previous_database = server_module.COMMON_DOCKER
        server_module.COMMON_DOCKER = Database(str(self.database_path), "database_deamon")
        try:
            with TestClient(app) as client:
                self.assertEqual(client.get("/").status_code, 200)
                self.assertEqual(client.get("/load_all_servers").status_code, 200)
                script_response = client.get("/web/main.js")
                self.assertEqual(script_response.status_code, 200)
                self.assertIn("isRestartedContainerSelected", script_response.text)
        finally:
            server_module.COMMON_DOCKER = previous_database


if __name__ == "__main__":
    unittest.main()