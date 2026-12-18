import threading
from collections import deque
from concurrent.futures import Future


class AIQueueFullError(RuntimeError):
    pass


class AIRequestQueue:
    def __init__(self, max_pending: int = 10):
        if isinstance(max_pending, bool) or not isinstance(max_pending, int) or max_pending < 1:
            raise ValueError("max_pending must be a positive integer")
        self.max_pending = max_pending
        self._pending = deque()
        self._active = {}
        self._running = False
        self._lock = threading.Lock()
        self._worker_started = False
        self._completed = 0
        self._failed = 0

    def submit(self, key, function, *args, **kwargs) -> Future:
        with self._lock:
            existing = self._active.get(key)
            if existing is not None:
                return existing
            if len(self._pending) >= self.max_pending:
                raise AIQueueFullError("The AI request queue is full; try again shortly")

            future = Future()
            self._active[key] = future
            self._pending.append((key, function, args, kwargs, future))
            if not self._worker_started:
                self._worker_started = True
                threading.Thread(target=self._work, name="logwatch-ai-queue", daemon=True).start()
            return future

    def _work(self) -> None:
        while True:
            with self._lock:
                if not self._pending:
                    self._running = False
                    self._worker_started = False
                    return
                key, function, args, kwargs, future = self._pending.popleft()
                self._running = True

            if not future.set_running_or_notify_cancel():
                with self._lock:
                    if self._active.get(key) is future:
                        del self._active[key]
                continue

            try:
                result = function(*args, **kwargs)
            except BaseException as error:
                future.set_exception(error)
                with self._lock:
                    self._failed += 1
            else:
                future.set_result(result)
                with self._lock:
                    self._completed += 1
            finally:
                with self._lock:
                    if self._active.get(key) is future:
                        del self._active[key]

    def status(self) -> dict[str, int | bool]:
        with self._lock:
            return {
                "pending": len(self._pending),
                "running": self._running,
                "active": len(self._active),
                "completed": self._completed,
                "failed": self._failed,
                "max_pending": self.max_pending,
            }