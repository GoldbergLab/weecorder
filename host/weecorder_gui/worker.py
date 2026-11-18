"""One background thread that owns every slow operation.

The thread runs an asyncio loop. BLE operations (bleak) are coroutines on
that loop; serial, parsing and subprocess work runs in the loop's default
executor. Two locks serialise all BLE work and all USB work respectively, so
two jobs can never fight over the radio or a port, while a BLE command and a
USB offload may overlap. Results come back to the GUI thread as Qt signals on
a Job object created in the GUI thread, so handlers run in the GUI thread.
"""
from __future__ import annotations

import asyncio
import threading
import traceback

from PySide6.QtCore import QObject, QThread, Signal


class Job(QObject):
    done = Signal(object)            # result
    failed = Signal(str)             # exception text (first line) ...
    failed_trace = Signal(str)       # ... and the full traceback
    progress = Signal(str, float)    # message, fraction 0..1 (or -1 = busy, unknown)

    def __init__(self, label: str):
        super().__init__()
        self.label = label
        self.cancel_requested = False

    def report(self, message: str, fraction: float = -1.0):
        self.progress.emit(message, fraction)


class Worker(QThread):
    LOCKS = ("ble", "usb", "flash", "emitter")

    def __init__(self):
        super().__init__()
        self.loop: asyncio.AbstractEventLoop | None = None
        self._ready = threading.Event()
        self.locks: dict[str, asyncio.Lock] = {}

    def run(self):
        self.loop = asyncio.new_event_loop()
        asyncio.set_event_loop(self.loop)
        self.locks = {name: asyncio.Lock() for name in self.LOCKS}
        self._ready.set()
        self.loop.run_forever()

    def shutdown(self):
        if self.loop is not None:
            self.loop.call_soon_threadsafe(self.loop.stop)
        self.wait(3000)

    def submit(self, label: str, coro_fn, *args, lock: str | None = None) -> Job:
        """Schedule coro_fn(job, *args) on the worker loop. Returns the Job
        whose signals deliver the outcome in the GUI thread."""
        self._ready.wait()
        job = Job(label)

        async def runner():
            try:
                if lock is not None:
                    async with self.locks[lock]:
                        result = await coro_fn(job, *args)
                else:
                    result = await coro_fn(job, *args)
                job.done.emit(result)
            except Exception as e:  # noqa: BLE001 - surfaced to the user
                job.failed.emit(f"{type(e).__name__}: {e}")
                job.failed_trace.emit(traceback.format_exc())

        asyncio.run_coroutine_threadsafe(runner(), self.loop)
        return job

    async def blocking(self, fn, *args):
        """Run a blocking function in the executor from inside a job coroutine."""
        return await self.loop.run_in_executor(None, fn, *args)
