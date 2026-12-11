import json
import sqlite3
import tempfile
import unittest
from contextlib import redirect_stderr
from io import StringIO
from pathlib import Path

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

    def test_checker_requests_fail_explicitly_until_phase_two(self) -> None:
        for request in (reqeust_type_1, reqeust_type_2):
            with self.subTest(request=request.__name__), self.assertRaisesRegex(RuntimeError, "deferred to phase 2"):
                request()

    def test_fastapi_starts_and_reads_the_initialized_database(self) -> None:
        previous_database = server_module.COMMON_DOCKER
        server_module.COMMON_DOCKER = Database(str(self.database_path), "database_deamon")
        try:
            with TestClient(app) as client:
                self.assertEqual(client.get("/").status_code, 200)
                self.assertEqual(client.get("/load_all_servers").status_code, 200)
        finally:
            server_module.COMMON_DOCKER = previous_database


if __name__ == "__main__":
    unittest.main()