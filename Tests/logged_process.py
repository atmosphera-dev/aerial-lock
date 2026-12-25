"""Own a fixture process and everything it starts, with its output in a file."""
import os
from pathlib import Path
import signal
import subprocess


class LoggedProcess(subprocess.Popen):
    """Lead a process group and write to a file instead of a pipe.

    A child can outlive the process that started it. It then keeps an inherited
    pipe open, so reading that pipe to EOF hangs. A file can always be read, and
    the group still names the child after its parent has gone.
    """

    def __init__(self, command, log, **options):
        self.log = Path(log)
        with self.log.open("wb") as output:
            super().__init__(command, stdout=output, stderr=subprocess.STDOUT,
                             start_new_session=True, **options)

    def output(self):
        return self.log.read_text(errors="replace")

    def stop(self):
        """Kill whatever is left of the group. A process that ended keeps its exit code."""
        try:
            os.killpg(self.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        self.wait(10)

    def __exit__(self, kind, error, trace):
        self.stop()
        if kind is not None:
            print(self.output(), end="", flush=True)
