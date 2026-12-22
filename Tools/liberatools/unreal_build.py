"""Starts Unreal's build tool (Build.bat) with a log file of its own.

Without -Log every build of this user writes %LOCALAPPDATA%/UnrealBuildTool/Log.txt, whichever engine and project it is for. A
build first moves the file of the one before away, and ends with an IOException when another build still writes it. -WaitMutex does not
help: it waits only for builds of the same engine installation. No option moves Trace.uba, which lies beside that log; the tool moves
it away in the same manner, but one that is being written can be moved. RunUAT gives its build a log of its own already."""
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Callable

from . import engine_run, paths
from .suite_run import folder_key

PAUSE_SECONDS = 2
# The build tool stops while it moves an old log away or opens the new one, before it has done any work.
_LOG_IN_USE = re.compile(r'\b(IO|UnauthorizedAccess)Exception: [^\n]*\n(\s+at [^\n]*\n)*?\s+at EpicGames\.Core\.\w+\.(BackupLogFile|AddFileWriter)\(')


def with_own_log(command: list[str], log: Path | None = None) -> list[str]:
    """The command with -Log=<log>, unless it names one. Without a log: one for each checkout."""
    if any(word.lower().startswith('-log=') for word in command):
        return command
    return [*command, f"-Log={log or paths.workspace_or_temp('ubt-logs', 'liberafx-ubt-logs') / folder_key(paths.REPOSITORY, 12) / 'Log.txt'}"]


def log_was_in_use(output: str) -> bool:
    return bool(_LOG_IN_USE.search(output))


def twice(build: Callable[[], tuple[engine_run.Exit, str]]) -> tuple[engine_run.Exit, str]:
    """Runs a build that returns how it ended and its output. When another build had the tool's log, that is a fault of the machine:
    it runs once more."""
    ended, output = build()
    if not ended.passed and log_was_in_use(output):
        print(f"Another Unreal build had the build tool's log ({ended.text()}): a second attempt in {PAUSE_SECONDS} s", flush=True)
        time.sleep(PAUSE_SECONDS)
        ended, output = build()
    return ended, output


def run(command: list[str]) -> int:
    """Runs Build.bat, shows its output as it comes and returns its exit code. The output goes through a file: a compiler's helper
    process that stays would keep a pipe open."""
    command = with_own_log(command)

    def build() -> tuple[engine_run.Exit, str]:
        with tempfile.TemporaryDirectory(prefix='liberafx-ubt-', ignore_cleanup_errors=True) as folder:
            file = Path(folder) / 'output.txt'
            with open(file, 'wb') as output, open(file, 'rb') as shown:
                def show() -> str:
                    sys.stdout.flush()
                    sys.stdout.buffer.write(shown.read())
                    sys.stdout.buffer.flush()
                    return ''
                ended = engine_run.wait(engine_run.start(command, stdout=output, stderr=subprocess.STDOUT), 0, show)
                show()
            return ended, file.read_text(encoding='utf-8', errors='replace')
    return twice(build)[0].code
