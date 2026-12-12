import asyncio
import json
import pathlib
import sys
import unittest
from unittest.mock import patch

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "controller"))

import server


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
        with patch("check_client.request_container_check", return_value={"return_code": 1}) as check, \
                patch.object(server, "_read_error_context", return_value=logs), \
                patch("ai.ai_connect.send_error_message", return_value=assessment) as analyze:
            result = asyncio.run(server.request_container_type_1(42))

        check.assert_called_once_with(42)
        analyze.assert_called_once_with(logs)
        self.assertEqual(result["id"], 42)
        self.assertEqual(result["errors"], logs)
        self.assertEqual(result["assessment"], assessment)

    def test_clean_container_does_not_call_gemini(self):
        with patch("check_client.request_container_check", return_value={"return_code": 0}), \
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

    def test_inventory_result_route_keeps_integer_status_handling(self):
        self.assertEqual(asyncio.run(server.answer_type2(0)), {"status": "no_changes"})


if __name__ == "__main__":
    unittest.main()