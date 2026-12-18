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
                patch.object(ai_connect, "request_ai", return_value=json.dumps(response)) as generate:
            result = ai_connect.send_error_message({"1": "ERROR database", "2": "FATAL startup"})

        self.assertEqual(retrieve.call_count, 1)
        self.assertIn("ERROR database", retrieve.call_args.args[0])
        self.assertIn("FATAL startup", retrieve.call_args.args[0])
        self.assertEqual(generate.call_count, 1)
        self.assertIn("Relevant RAG entry", generate.call_args.args[0])
        self.assertEqual(result, response)

    def test_request_ai_dispatches_to_the_selected_provider(self):
        with patch.dict(os.environ, {"AI_PROVIDER": "ollama"}), \
                patch.object(ai_connect, "request_ai_ollama", return_value="ollama response") as ollama, \
                patch.object(ai_connect, "request_ai_gemini") as gemini:
            self.assertEqual(ai_connect.request_ai("prompt"), "ollama response")

        ollama.assert_called_once_with("prompt")
        gemini.assert_not_called()

    def test_request_ai_rejects_an_unknown_provider(self):
        with patch.dict(os.environ, {"AI_PROVIDER": "unknown"}):
            with self.assertRaisesRegex(RuntimeError, "AI_PROVIDER"):
                ai_connect.request_ai("prompt")

    def test_request_ai_defaults_to_gemini(self):
        with patch.dict(os.environ, {"AI_PROVIDER": "gemini"}), \
                patch.object(ai_connect, "request_ai_gemini", return_value="gemini response") as gemini, \
                patch.object(ai_connect, "request_ai_ollama") as ollama:
            self.assertEqual(ai_connect.request_ai("prompt"), "gemini response")

        gemini.assert_called_once_with("prompt")
        ollama.assert_not_called()

    def test_ollama_request_sends_json_payload_and_returns_response(self):
        response = Mock()
        response.read.return_value = b'{"response":"{}"}'
        response.__enter__ = Mock(return_value=response)
        response.__exit__ = Mock(return_value=False)
        with patch.dict(os.environ, {"OLLAMA_BASE_URL": "http://ollama:11434", "OLLAMA_MODEL": "llama3.1"}), \
                patch.object(ai_connect, "urlopen", return_value=response) as urlopen:
            result = ai_connect.request_ai_ollama("combined prompt")

        request = urlopen.call_args.args[0]
        self.assertEqual(request.full_url, "http://ollama:11434/api/generate")
        self.assertEqual(json.loads(request.data), {
            "model": "llama3.1",
            "prompt": "combined prompt",
            "stream": False,
            "format": "json",
            "options": {"temperature": 0.2},
        })
        self.assertEqual(result, "{}")

    def test_ollama_response_errors_name_the_provider(self):
        with self.assertRaisesRegex(RuntimeError, "Ollama"):
            ai_connect._parse_assessment("not json", provider="Ollama")

    def test_ollama_rejects_a_malformed_response_envelope(self):
        response = Mock()
        response.read.return_value = b'{"response":null}'
        response.__enter__ = Mock(return_value=response)
        response.__exit__ = Mock(return_value=False)
        with patch.object(ai_connect, "urlopen", return_value=response):
            with self.assertRaisesRegex(RuntimeError, "Ollama returned an invalid"):
                ai_connect.request_ai_ollama("prompt")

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