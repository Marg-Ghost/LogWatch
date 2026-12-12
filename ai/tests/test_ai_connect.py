import json
import os
import sys
import types
import unittest
from unittest.mock import Mock, patch

import ai.ai_connect as ai_connect
from ai.VectorDB import croma_db


class AIConnectTests(unittest.TestCase):
    def test_prompt_groups_all_log_lines_in_numeric_order_with_rag_context(self):
        prompt = ai_connect.build_analysis_prompt(
            {"10": "older error", "2": "newer error"},
            ["Known error solution: restart the service"],
        )

        self.assertIn("as one incident", prompt)
        self.assertLess(prompt.index("2: newer error"), prompt.index("10: older error"))
        self.assertIn("Known error solution: restart the service", prompt)
        self.assertEqual(prompt.count("Docker log excerpt:"), 1)

    def test_send_error_message_sends_one_combined_prompt_and_validates_assessment(self):
        response = {
            "severity_score": 8,
            "severity_label": "high",
            "summary": "The service is failing.",
            "root_causes": ["Database unavailable"],
            "recommended_actions": ["Check the database"],
            "confidence": 0.9,
        }
        with patch.object(ai_connect, "_retrieve_context", return_value=["Relevant RAG entry"]) as retrieve, \
                patch.object(ai_connect, "request_ai_gemini", return_value=json.dumps(response)) as generate:
            result = ai_connect.send_error_message({"1": "ERROR database", "2": "FATAL startup"})

        self.assertEqual(retrieve.call_count, 1)
        self.assertIn("ERROR database", retrieve.call_args.args[0])
        self.assertIn("FATAL startup", retrieve.call_args.args[0])
        self.assertEqual(generate.call_count, 1)
        self.assertIn("Relevant RAG entry", generate.call_args.args[0])
        self.assertEqual(result, response)

    def test_empty_rag_collections_return_no_context(self):
        class EmptyCollection:
            def count(self):
                return 0

            def query(self, **kwargs):
                self.fail("An empty RAG collection must not be queried")

        with patch.object(croma_db, "_get_collections", return_value=(EmptyCollection(), EmptyCollection())):
            self.assertEqual(croma_db.retrieve_context("database failure"), [])

    def test_invalid_gemini_scores_are_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "severity score"):
            ai_connect._parse_assessment(json.dumps({
                "severity_score": 11,
                "severity_label": "high",
                "summary": "summary",
                "root_causes": [],
                "recommended_actions": [],
                "confidence": 0.5,
            }))

    def test_gemini_request_sends_the_combined_prompt(self):
        fake_google = types.ModuleType("google")
        fake_genai = types.ModuleType("google.genai")
        fake_types = types.ModuleType("google.genai.types")
        generate = Mock(return_value=types.SimpleNamespace(text="{}"))
        fake_genai.Client = Mock(return_value=types.SimpleNamespace(models=types.SimpleNamespace(generate_content=generate)))
        fake_google.genai = fake_genai
        fake_types.GenerateContentConfig = Mock(return_value="json-config")
        with patch.dict(os.environ, {"GEMINI_API_KEY": "test-key"}), patch.dict(sys.modules, {
            "google": fake_google, "google.genai": fake_genai, "google.genai.types": fake_types,
        }):
            self.assertEqual(ai_connect.request_ai_gemini("combined Docker context"), "{}")
        fake_genai.Client.assert_called_once_with(api_key="test-key")
        self.assertEqual(generate.call_args.kwargs["contents"], "combined Docker context")

    def test_gemini_request_requires_a_process_environment_key(self):
        with patch.dict(os.environ, {"GEMINI_API_KEY": ""}):
            with self.assertRaisesRegex(RuntimeError, "process environment"):
                ai_connect.request_ai_gemini("combined Docker context")


if __name__ == "__main__":
    unittest.main()