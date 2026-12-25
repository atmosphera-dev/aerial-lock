#!/usr/bin/env python3
"""A fixture process is readable and stoppable even when its child outlives it."""
import contextlib
import io
from pathlib import Path
import signal
import sys
import tempfile
import time
import unittest

from logged_process import LoggedProcess
from process_state import process_exited


def wait_for(predicate, what):
    deadline = time.monotonic() + 10
    while not predicate():
        assert time.monotonic() < deadline, "timed out: " + what
        time.sleep(0.01)


class LoggedProcessTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="logged-process-")
        self.addCleanup(directory.cleanup)
        self.log = Path(directory.name) / "output.log"

    def start(self, script):
        process = LoggedProcess([sys.executable, "-c", script], self.log)
        self.addCleanup(process.stop)
        return process

    def test_child_holding_the_output_neither_blocks_reading_nor_survives(self):
        process = self.start("import os, signal, subprocess\n"
                             "print(subprocess.Popen(['sleep', '60']).pid, flush=True)\n"
                             "os.kill(os.getpid(), signal.SIGKILL)\n")
        self.assertEqual(process.wait(10), -signal.SIGKILL)
        child = int(process.output())
        self.assertFalse(process_exited(child), "the child must outlive its parent")
        process.stop()
        wait_for(lambda: process_exited(child), "the child to end")

    def test_failure_is_kept_and_shows_the_output_of_a_stubborn_process(self):
        shown = io.StringIO()
        with contextlib.redirect_stdout(shown), self.assertRaisesRegex(AssertionError, "^original$"):
            with self.start("import signal, time\n"
                            "signal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
                            "print('ready', flush=True)\n"
                            "time.sleep(60)\n") as process:
                wait_for(lambda: process.output() == "ready\n", "the process to start")
                raise AssertionError("original")
        self.assertEqual(process.returncode, -signal.SIGKILL)
        self.assertEqual(shown.getvalue(), "ready\n")

    def test_normal_exit_keeps_its_code_and_prints_nothing(self):
        shown = io.StringIO()
        with contextlib.redirect_stdout(shown):
            with self.start("import sys; print('out'); print('err', file=sys.stderr); raise SystemExit(3)") as process:
                self.assertEqual(process.wait(10), 3)
        process.stop()
        self.assertEqual(process.returncode, 3)
        self.assertEqual(sorted(process.output().split()), ["err", "out"])
        self.assertEqual(shown.getvalue(), "")


if __name__ == "__main__":
    unittest.main(verbosity=2)
