import json
import pathlib
import socket
import sqlite3
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import check_client


class CheckClientTests(unittest.TestCase):
    def test_request_container_check_sends_only_the_requested_container(self):
        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        server.settimeout(5)
        host, port = server.getsockname()
        requests = []

        def receive_request():
            connection, _ = server.accept()
            with connection:
                payload = bytearray()
                while b"\n" not in payload:
                    payload.extend(connection.recv(4096))
                request = json.loads(payload.decode("utf-8").splitlines()[0])
                requests.append(request)
                connection.sendall(json.dumps({
                    "ok": True,
                    "id": request["id"],
                    "type": 1,
                    "return_code": 1,
                }).encode("utf-8") + b"\n")

        listener = threading.Thread(target=receive_request)
        listener.start()
        try:
            with patch.object(check_client, "HOST", host), patch.object(check_client, "PORT", port):
                response = check_client.request_container_check(204)
        finally:
            listener.join(timeout=6)
            server.close()

        self.assertFalse(listener.is_alive())
        self.assertEqual(requests, [{"id": 204, "type": 1}])
        self.assertEqual(response["return_code"], 1)

    def test_request_type_1_sends_every_server_by_importance_and_reads_replies(self):
        with tempfile.TemporaryDirectory() as temporary_directory:
            database_path = pathlib.Path(temporary_directory) / "Docker.db"
            database = sqlite3.connect(database_path)
            try:
                database.execute("CREATE TABLE database_deamon (id INTEGER, importance INTEGER)")
                database.executemany(
                    "INSERT INTO database_deamon (id, importance) VALUES (?, ?)",
                    [(101, 2), (102, 5), (103, 4)],
                )
                database.commit()
            finally:
                database.close()

            server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            server.bind(("127.0.0.1", 0))
            server.listen(3)
            server.settimeout(5)
            host, port = server.getsockname()
            requests = []
            failures = []

            def receive_requests():
                try:
                    for _ in range(3):
                        connection, _ = server.accept()
                        with connection:
                            payload = bytearray()
                            while b"\n" not in payload:
                                chunk = connection.recv(4096)
                                if not chunk:
                                    break
                                payload.extend(chunk)
                            request = json.loads(payload.decode("utf-8").splitlines()[0])
                            requests.append(request)
                            response = {"ok": True, "id": request["id"], "type": 1, "return_code": 0}
                            connection.sendall(json.dumps(response).encode("utf-8") + b"\n")
                except Exception as error:
                    failures.append(error)

            listener = threading.Thread(target=receive_requests)
            listener.start()
            try:
                with patch.object(check_client, "HOST", host), patch.object(check_client, "PORT", port), \
                        patch("data.get_data.get_database_path", return_value=database_path):
                    responses = check_client.reqeust_type_1()
            finally:
                listener.join(timeout=6)
                server.close()

            self.assertFalse(listener.is_alive(), "The mock C++ server must receive every request")
            self.assertEqual(len(requests), 3, f"Mock server failures: {failures}")
            self.assertEqual(failures, [])
            self.assertEqual([request["id"] for request in requests], [102, 103, 101])
            self.assertEqual([request["type"] for request in requests], [1, 1, 1])
            self.assertEqual(len(responses), 3)
            self.assertTrue(all(response["ok"] for response in responses))


if __name__ == "__main__":
    unittest.main()