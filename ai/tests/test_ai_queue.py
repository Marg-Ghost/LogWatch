import threading
import unittest

from ai.ai_queue import AIQueueFullError, AIRequestQueue


class AIRequestQueueTests(unittest.TestCase):
    def test_jobs_run_fifo_and_never_in_parallel(self):
        queue = AIRequestQueue(max_pending=3)
        first_started = threading.Event()
        release_first = threading.Event()
        state_lock = threading.Lock()
        running = 0
        maximum_running = 0
        results = []

        def first_job():
            nonlocal running, maximum_running
            with state_lock:
                running += 1
                maximum_running = max(maximum_running, running)
            first_started.set()
            release_first.wait(2)
            results.append("first")
            with state_lock:
                running -= 1
            return "first"

        def later_job(name):
            nonlocal running, maximum_running
            with state_lock:
                running += 1
                maximum_running = max(maximum_running, running)
            results.append(name)
            with state_lock:
                running -= 1
            return name

        first = queue.submit("first", first_job)
        self.assertTrue(first_started.wait(1))
        second = queue.submit("second", later_job, "second")
        third = queue.submit("third", later_job, "third")
        self.assertEqual(queue.status()["pending"], 2)
        release_first.set()

        self.assertEqual([first.result(2), second.result(2), third.result(2)], ["first", "second", "third"])
        self.assertEqual(results, ["first", "second", "third"])
        self.assertEqual(maximum_running, 1)

    def test_failed_job_does_not_prevent_later_job(self):
        queue = AIRequestQueue(max_pending=2)

        def fail():
            raise RuntimeError("provider failed")

        failed = queue.submit("failed", fail)
        following = queue.submit("following", lambda: "processed")

        with self.assertRaisesRegex(RuntimeError, "provider failed"):
            failed.result(2)
        self.assertEqual(following.result(2), "processed")
        self.assertEqual(queue.status()["failed"], 1)
        self.assertEqual(queue.status()["completed"], 1)

    def test_same_active_key_shares_a_future_and_runs_once(self):
        queue = AIRequestQueue(max_pending=1)
        started = threading.Event()
        release = threading.Event()
        calls = []

        def job():
            calls.append("called")
            started.set()
            release.wait(2)
            return "assessment"

        first = queue.submit((7, "context"), job)
        self.assertTrue(started.wait(1))
        duplicate = queue.submit((7, "context"), job)
        self.assertIs(first, duplicate)
        release.set()

        self.assertEqual(first.result(2), "assessment")
        self.assertEqual(calls, ["called"])

    def test_full_pending_queue_rejects_new_distinct_job(self):
        queue = AIRequestQueue(max_pending=1)
        started = threading.Event()
        release = threading.Event()

        def blocked_job():
            started.set()
            release.wait(2)
            return "done"

        running = queue.submit("running", blocked_job)
        self.assertTrue(started.wait(1))
        waiting = queue.submit("waiting", lambda: "waited")
        with self.assertRaises(AIQueueFullError):
            queue.submit("rejected", lambda: "no")
        self.assertEqual(queue.status()["pending"], 1)
        self.assertTrue(queue.status()["running"])
        release.set()

        self.assertEqual(running.result(2), "done")
        self.assertEqual(waiting.result(2), "waited")


if __name__ == "__main__":
    unittest.main()