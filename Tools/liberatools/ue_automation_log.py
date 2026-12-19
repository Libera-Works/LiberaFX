"""Reads an Unreal automation log (UnrealEditor-Cmd -ExecCmds "Automation RunTests ...") and decides whether the run passed.

The Unreal runner fails on any problem listed here; Tools/Test-UeAutomationLog.py checks it on made-up logs. A run passes
only when the editor did not crash, at least one test matched, every matched test logged its "Test Completed" line, and none
of them failed. Counting "Result={Success}" lines alone passed a run whose editor crashed in the middle (#250: five tests had
passed, the sixth asserted and the rest never ran). #280: the loud skips (test_skips.py) are listed; the runner reports them."""
import dataclasses
import re
from pathlib import Path

from .test_skips import Skip, find_skips

# Lines that mean the editor died (an assert, a fatal error or an unhandled exception), not a test failure.
_CRASHES = ('appError called:', '=== Critical error: ===', 'Fatal error!', 'Unhandled Exception:', 'Assertion failed:')
_FOUND = re.compile(r'Found (\d+) automation tests', re.IGNORECASE)
_STARTED = re.compile(r'Test Started\. Name=\{[^}]*\} Path=\{([^}]+)\}', re.IGNORECASE)
_COMPLETED = re.compile(r'Test Completed\. Result=\{([^}]+)\} Name=\{[^}]*\} Path=\{([^}]+)\}', re.IGNORECASE)


@dataclasses.dataclass
class Outcome:
    requested: int                 # -1: the run never started its tests
    completed: dict[str, str]      # test -> result
    passed: int
    failed: list[str]
    crash: str                     # the line that says so, '' without a crash
    crash_test: str                # the test that was running then
    problems: list[str]
    skipped: list[Skip]


class RunningTest:
    """Follows the log of an editor that still runs: each call reads what is new and returns the test that started last."""

    def __init__(self, log: Path):
        self.log, self.place, self.rest, self.test = log, 0, '', ''

    def __call__(self) -> str:
        try:
            with open(self.log, 'rb') as file:
                file.seek(self.place)
                new = file.read()
        except OSError:   # not there yet
            return self.test
        self.place += len(new)
        lines = (self.rest + new.decode('utf-8', errors='replace')).split('\n')
        self.rest = lines.pop()
        for line in lines:
            if match := _STARTED.search(line):
                self.test = match[1]
        return self.test


def read_automation_log(lines: list[str], editor_exit_code: int = 0) -> Outcome:
    requested = -1
    started: list[str] = []
    completed: dict[str, str] = {}
    crash = crash_test = running = ''
    for line in lines:
        if match := _FOUND.search(line):
            requested = int(match[1])
        elif match := _STARTED.search(line):
            running = match[1]
            started.append(running)
        elif match := _COMPLETED.search(line):
            completed[match[2]] = match[1]
            if running == match[2]:
                running = ''
        elif not crash and any(pattern in line for pattern in _CRASHES):
            crash, crash_test = line.strip(), running
    problems = []
    if crash:
        problems.append(f"The editor crashed {f'while {crash_test} was running' if crash_test else 'outside a test'}: {crash}")
    if requested < 0:
        problems.append('No "Found N automation tests" line: the run never started its tests.')
    elif requested == 0:
        problems.append('The filter matched no automation test.')
    failed = [test for test, result in completed.items() if result.lower() == 'fail']
    problems += [f'{test} failed.' for test in failed]
    problems += [f'{test} started but never completed.' for test in dict.fromkeys(started) if test not in completed and test != crash_test]
    if len(completed) < requested:
        problems.append(f'Only {len(completed)} of {requested} matched tests completed.')
    if editor_exit_code != 0 and not crash:
        problems.append(f'The editor exited with code {editor_exit_code}.')
    passed = sum(1 for result in completed.values() if result.lower() == 'success')
    return Outcome(requested, completed, passed, failed, crash, crash_test, problems, find_skips(lines))
