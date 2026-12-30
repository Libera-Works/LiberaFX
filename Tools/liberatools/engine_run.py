"""What the engine test runners share: which tests run, starting an engine with a time limit, and the results."""
import dataclasses
import json
import os
import shutil
import subprocess
import sys
import time
from collections.abc import Callable
from pathlib import Path

from . import crash_dialogs, files, paths, processes, test_captures, test_skips


class RunError(Exception):
    """The run cannot start or go on; the message says why."""


@dataclasses.dataclass
class Result:
    test: str
    result: str          # PASS, FAIL or SKIP
    seconds: int = 0
    detail: str = ''
    condition: str = ''   # what a skipped test misses
    variant: str = ''     # Godot: the renderer


@dataclasses.dataclass
class Exit:
    """How an engine process ended. why: '' by itself, else who ended it ('timeout', 'script error', ...)."""
    code: int
    why: str = ''

    @property
    def passed(self) -> bool:
        return self.code == 0 and not self.why

    def text(self) -> str:
        note = crash_dialogs.crash_note(self.code)
        return f'exit {self.code}' + (f' ({note})' if note else '')


def say_end(what: str, ended: Exit) -> Exit:
    """#569: every engine process leaves its exit code in the log, also 0: one that dies without a word leaves nothing else."""
    print(f'ENDED {what}: {ended.text()}' + (f', stopped: {ended.why}' if ended.why else ''), flush=True)
    return ended


def open_output() -> None:
    """Every line goes out at once, also into a pipe, and a character the console lacks does not end the run."""
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace', line_buffering=True)


# --- Which tests -----------------------------------------------------------------------------------------------------
def split_names(text: str) -> list[str]:
    return [name.strip() for name in text.split(',') if name.strip()]


def choose(text: str, entries: dict[str, dict], manifest: str) -> list[str]:
    """The names in text ("a,b"), or every entry for "all" or nothing; manual measurements run by name only."""
    names = split_names(text)
    if not names or 'all' in names:
        return [name for name, entry in entries.items() if not entry.get('manual')]
    unknown = [name for name in names if name not in entries]
    if unknown:
        raise RunError(f"Not in {manifest}: {', '.join(unknown)}")
    return list(dict.fromkeys(names))


# --- Files -----------------------------------------------------------------------------------------------------------
def new_folder(folder: Path) -> Path:
    files.remove_tree(folder)
    folder.mkdir(parents=True)
    return folder


def copy_listed(listed: list[dict], source: Path, target: Path) -> list[str]:
    """Copies a manifest entry's files ({from, to, directory}: directory copies the folder's contents). Returns the missing ones."""
    missing = []
    for item in listed:
        here, there = source / item['from'], target / item['to']
        if not here.exists():
            missing.append(item['from'])
        elif item.get('directory'):
            shutil.copytree(here, there, dirs_exist_ok=True)
        else:
            there.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(here, there)
    return missing


def test_binary(folder: Path, repo: Path, build_log: Path | None = None) -> Path:
    """The editor test program in folder, built there when it is missing."""
    program = folder / processes.program_name('CommentImageSmokeTests')
    if not program.is_file():
        command = ['dotnet', 'build', str(repo / 'Tests/CommentImageSmokeTests.csproj'), '-c', 'Release', '-nodeReuse:false', '-o', str(folder)]
        if build_log:
            with open(build_log, 'wb') as log:
                code = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT).returncode
        else:
            code = subprocess.run(command).returncode
        if code or not program.is_file():
            raise RunError(f'Building the editor test binary into {folder} failed.' + (f' See {build_log}.' if build_log else ''))
    return program


# --- Processes -------------------------------------------------------------------------------------------------------
def start(command: list[str], **options) -> subprocess.Popen:
    """Every engine or test process of a runner starts here (the tests put their own program in its place)."""
    return subprocess.Popen(command, stdin=subprocess.DEVNULL, **options)


LEFT_OVER_SECONDS = 15.0   # for what still runs when its engine has ended: a crash reporter writes its report


def signed(code: int) -> int:
    """Windows exit codes as they are usually written: a crash is -1073741819, not 3221225477."""
    return code - (1 << 32) if code >= 1 << 31 else code


def wait(process: subprocess.Popen, seconds: float, watch: Callable[[], str] | None = None, at_timeout: Callable[[], str] | None = None) -> Exit:
    """Waits for the process to end, at most seconds (0 = no limit). watch is asked every second and ends the run with the
    reason it returns. at_timeout is asked before the processes are stopped and may name a better reason than 'timeout'."""
    deadline = time.monotonic() + seconds if seconds > 0 else float('inf')
    try:
        ended = _wait(process, deadline, watch, at_timeout)
        # A test that fails or crashes by itself does not end what it had started.
        if left := processes.stop_left_over(process.pid, LEFT_OVER_SECONDS):
            print(f"LEFT OVER, stopped: {', '.join(left)}", flush=True)
        return ended
    except BaseException:   # Ctrl+C, or asked to end: it must not go on without the lock
        processes.stop_tree(process.pid)
        raise


def _wait(process: subprocess.Popen, deadline: float, watch: Callable[[], str] | None, at_timeout: Callable[[], str] | None) -> Exit:
    while True:
        try:
            return Exit(signed(process.wait(min(1.0, max(0.0, deadline - time.monotonic())))))
        except subprocess.TimeoutExpired:
            why = watch() if watch else ''
            if not why and time.monotonic() >= deadline:
                why = (at_timeout() if at_timeout else '') or 'timeout'
            if why:
                processes.stop_tree(process.pid)
                return Exit(signed(process.wait()), why)


def environment(*changes: dict[str, str | None]) -> dict[str, str]:
    """This process's variables with the changes; None takes a variable out."""
    merged = dict(os.environ)
    for change in changes:
        for name, value in change.items():
            if value is None:
                merged.pop(name, None)
            else:
                merged[name] = value
    return merged


# --- Results ---------------------------------------------------------------------------------------------------------
def first_skip(log: Path, test: str) -> test_skips.Skip | None:
    """#280: a test that ran without its body logs LIBERA-SKIP and counts as SKIP, not PASS."""
    found = test_skips.find_skips(test_skips.read_log(log), test) if log.is_file() else []
    return found[0] if found else None


def capture_variable(folder: Path | None) -> dict[str, str | None]:
    return {test_captures.VARIABLE: str(folder) if folder else None}


def refuse_skips(engine: str, results: list[Result]) -> None:
    """#280: a skip the allowlist does not name fails a Select-Tests engine run (LIBERAFX_REQUIRE_NO_SKIPS=1)."""
    for result in [result for result in results if result.result == 'SKIP']:
        if test_skips.unallowed_skips(engine, [test_skips.Skip(result.test, result.condition)]):
            result.result = 'FAIL'
            result.detail = f'skipped ({{{result.condition}}}) and {paths.SKIP_ALLOWLIST} does not allow it: {result.detail}'


def write_json(path: Path, value) -> None:
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def print_table(rows: list[dict]) -> None:
    if not rows:
        return
    widths = {name: max(len(name), *(len(str(row[name])) for row in rows)) for name in rows[0]}
    print()
    for row in [{name: name for name in widths}, {name: '-' * len(name) for name in widths}, *rows]:
        print(' '.join(str(row[name]).ljust(width) for name, width in widths.items()).rstrip()[:220])
    print()


def finish(title: str, rows: list[dict], output: Path) -> int:
    """Prints the table, writes results.json (Select-Tests and the local CI read the failed tests from it) and returns the
    runner's exit code."""
    print_table(rows)
    write_json(output / 'results.json', rows)
    count = {kind: sum(1 for row in rows if row['Result'] == kind) for kind in ('PASS', 'FAIL', 'SKIP')}
    print(f"{title}: {count['PASS']} passed, {count['FAIL']} failed, {count['SKIP']} skipped")
    return 1 if count['FAIL'] else 0


def print_tail(lines: list[str]) -> None:
    for line in lines:
        print(f'     {line}')
