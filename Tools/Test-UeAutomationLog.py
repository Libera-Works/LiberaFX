"""Checks Tools/liberatools/ue_automation_log.py, which decides whether an Unreal automation run passed, and test_skips.py, on
made-up logs shaped like real ones (#250: an editor that asserted during the sixth of seven tests was reported "Success: 5"
with exit 0)."""
import os
import sys
import tempfile
from pathlib import Path

from liberatools.test_skips import Skip, find_skips, read_allowlist, read_log, unallowed_skips
from liberatools.ue_automation_log import read_automation_log

CLOCK = '[2026.12.16-20.14.15:360][106]'


def check(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(f'Test-UeAutomationLog: {message}')


def found(count: int) -> str:
    return f"{CLOCK}LogAutomationCommandLine: Display: Found {count} automation tests based on 'Libera.A+Libera.B'"


def started(path: str) -> str:
    return f"{CLOCK}LogAutomationController: Display: Test Started. Name={{{path.split('.')[-1]}}} Path={{{path}}}"


def done(path: str, result: str = 'Success') -> str:
    return f"{CLOCK}LogAutomationController: Display: Test Completed. Result={{{result}}} Name={{{path.split('.')[-1]}}} Path={{{path}}}"


def main() -> None:
    # A clean run: every matched test completed with Success.
    clean = read_automation_log([found(2), started('Libera.A'), done('Libera.A'), started('Libera.B'), done('Libera.B')])
    check(not clean.problems and clean.passed == 2 and clean.requested == 2, f'a clean run passes: {clean.problems}')

    # The #250 shape: tests pass, then the editor asserts inside the next one; the rest never run.
    crashed = read_automation_log([
        found(3), started('Libera.A'), done('Libera.A'), started('Libera.Runtime.FixedStep'),
        f'{CLOCK}LogWindows: Error: appError called: Assertion failed: LocalCurrentBreadcrumb == FRHIBreadcrumbNode::Sentinel [File:RenderGraphBuilder.cpp] [Line: 1824]',
        f'{CLOCK}LogWindows: Error: === Critical error: ==='], 3)
    text = '\n'.join(crashed.problems)
    check(crashed.crash_test == 'Libera.Runtime.FixedStep', f'the crash names the running test ({crashed.crash_test})')
    check('while Libera.Runtime.FixedStep was running' in text and 'appError' in text, f'the message says which test was running: {text}')
    check('Only 1 of 3' in text, 'the missing results are counted')
    check('never completed' not in text and 'exited with' not in text, f'the crash is reported once: {text}')
    outside = read_automation_log([found(1), started('Libera.A'), done('Libera.A'), 'Fatal error!'])
    check(outside.crash_test == '' and 'outside a test' in outside.problems[0], 'a crash after the last test fails the run too')

    # A test that started and never completed, with no crash line (the editor was killed).
    cut = read_automation_log([found(2), started('Libera.A'), done('Libera.A'), started('Libera.B')])
    check('Libera.B started but never completed.' in cut.problems, 'a missing completion marker fails')
    # Fewer completed than matched, nothing started (the run quit early).
    short = read_automation_log([found(4), started('Libera.A'), done('Libera.A')])
    check('Only 1 of 4 matched tests completed.' in short.problems, 'fewer completed tests than matched fails')
    # A failed test, no tests matched, and a log that never reached the test list.
    failed = read_automation_log([found(1), started('Libera.A'), done('Libera.A', 'Fail')])
    check(failed.failed == ['Libera.A'] and bool(failed.problems), 'a failed test fails the run')
    check(bool(read_automation_log([found(0)]).problems), 'a filter that matches nothing fails')
    check(bool(read_automation_log([]).problems), 'an empty log fails')
    # A non-zero editor exit code alone fails too.
    check(bool(read_automation_log([found(1), started('Libera.A'), done('Libera.A')], 1).problems), 'a non-zero editor exit fails')

    # #280 loud skips: a skipped test is listed with its condition; under LIBERAFX_REQUIRE_NO_SKIPS only allowlisted skips pass.
    line = f'{CLOCK}LogAutomationController: Warning: LIBERA-SKIP [Libera.B] {{argument:LiberaFooFixture}} needs -LiberaFooFixture=<path> [C:/x/Foo.cpp(12)]'
    run = read_automation_log([found(2), started('Libera.A'), done('Libera.A'), started('Libera.B'), line, line, done('Libera.B')])
    check(not run.problems, 'a skip alone is reported, not a problem of the run')
    check(run.skipped == [Skip('Libera.B', 'argument:LiberaFooFixture', 'needs -LiberaFooFixture=<path>')],
          f'the skip is listed once and names its test, condition and reason ({run.skipped})')
    os.environ.pop('LIBERAFX_REQUIRE_NO_SKIPS', None)
    check(unallowed_skips('unreal', run.skipped, []) == [], 'a run started by hand only reports skips')
    os.environ['LIBERAFX_REQUIRE_NO_SKIPS'] = '1'
    entry = {'engine': 'unreal', 'test': 'Libera.*', 'condition': 'argument:LiberaFooFixture', 'reason': 'test'}
    check(unallowed_skips('unreal', run.skipped, []) == run.skipped, 'an engine run fails on an unlisted skip')
    check(unallowed_skips('unreal', run.skipped, [entry]) == [], 'an allowlisted skip (prefix, same condition) passes')
    for change in ({'condition': 'gpu:sm5'}, {'engine': 'unity'}, {'test': 'Libera.C'}, {'test': 'Libera.C*'}, {'test': 'Libera'}):
        check(unallowed_skips('unreal', run.skipped, [entry | change]) == run.skipped, f'an entry with another {change} does not allow it')
    check(unallowed_skips('unreal', run.skipped, [entry | {'test': 'Libera.B'}]) == [], 'an entry for the test itself allows it')
    unity = find_skips(['LIBERA-SKIP {platform:windows} discovery is Windows-only'], 'LiberaFx.Unity.Editor.Foo.Run')
    check(unity == [Skip('LiberaFx.Unity.Editor.Foo.Run', 'platform:windows', 'discovery is Windows-only')],
          'a Unity/Godot skip line takes the test name from the runner')
    check(all({'engine', 'test', 'condition', 'reason'} <= item.keys() for item in read_allowlist()) and bool(read_allowlist()),
          "the project's allowlist is found, and each entry has its reason")

    # Engines write their logs as UTF-8 with or without a mark, or UTF-16.
    with tempfile.TemporaryDirectory() as folder:
        for encoding in ('utf-8', 'utf-8-sig', 'utf-16'):
            log = Path(folder) / 'ue.log'
            log.write_bytes(f'{found(1)}\r\n{started("Libera.炎")}\r\n{done("Libera.炎")}\r\n'.encode(encoding))
            check(read_automation_log(read_log(log)).completed == {'Libera.炎': 'Success'}, f'a log in {encoding} is read')
    print('Test-UeAutomationLog: OK')


if __name__ == '__main__':
    sys.exit(main())
