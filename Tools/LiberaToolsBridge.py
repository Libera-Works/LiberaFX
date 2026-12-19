"""What the scripts that are still PowerShell need from Tools/liberatools (#315, docs/design/python-scripts.md). Not for use
by hand, and not for Python scripts: they import the package. Each stage of #315 deletes the commands nobody calls any more.

Results go to stdout (lists and records as JSON), messages to stderr. Exit 1 = it failed, the message says why."""
import argparse
import dataclasses
import json
import sys
from pathlib import Path

from liberatools import crash_dialogs, engine_lock, test_captures, test_skips, ue_automation_log


def say(text: str) -> None:
    print(text, file=sys.stderr, flush=True)


def show(value) -> None:
    print(json.dumps(value))   # ASCII only: PowerShell reads it with the console's code page


def skip_rows(skips: list[test_skips.Skip]) -> list[dict]:
    return [{'Test': skip.test, 'Condition': skip.condition, 'Reason': skip.reason} for skip in skips]


def lock_enter(options) -> None:
    """Takes the lock for the calling script and prints whose it is: the value of LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE>."""
    locks = engine_lock.EngineLocks(options.owner_pid, say)
    print(locks.enter(options.engine, options.purpose))


def lock_exit(options) -> None:
    engine_lock.EngineLocks(options.owner_pid, say).release(options.engine)


def lock_stop_waiters(options) -> None:
    for root in engine_lock.stop_waiters(options.pid):
        print(root)


def no_crash_dialogs(options) -> None:
    crash_dialogs.disable_crash_dialogs(options.pid)


def capture_summary(options) -> None:
    show(test_captures.capture_summary(options.root))


def unallowed_skips(options) -> None:
    """Reads [{Test, Condition}, ...] and prints the places (from 0) of those that fail the run."""
    given = [test_skips.Skip(row['Test'] or '', row['Condition'] or '') for row in json.loads(sys.stdin.buffer.read().decode('utf-8-sig'))]
    refused = test_skips.unallowed_skips(options.engine, given)
    show([place for place, skip in enumerate(given) if skip in refused])


def ue_log(options) -> None:
    lines = test_skips.read_log(options.log) if options.log.is_file() else []
    outcome = ue_automation_log.read_automation_log(lines, options.exit_code)
    row = {''.join(part.capitalize() for part in name.split('_')): value for name, value in dataclasses.asdict(outcome).items()}
    show({**row, 'Completed': len(outcome.completed), 'Skipped': skip_rows(outcome.skipped)})


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)

    def command(name: str, run, *arguments: tuple) -> None:
        sub = commands.add_parser(name, description=run.__doc__)
        sub.set_defaults(run=run)
        for names, settings in arguments:
            sub.add_argument(*names.split(), **settings)
    owner = ('--owner-pid', {'type': int, 'required': True})
    engine = ('engine', {})
    command('lock-enter', lock_enter, engine, owner, ('--purpose', {'required': True}))
    command('lock-exit', lock_exit, engine, owner)
    command('lock-stop-waiters', lock_stop_waiters, ('pid', {'type': int, 'nargs': '+'}))
    command('no-crash-dialogs', no_crash_dialogs, ('--pid', {'type': int, 'required': True}))
    command('capture-summary', capture_summary, ('root', {'type': Path}))
    command('unallowed-skips', unallowed_skips, engine)
    command('ue-log', ue_log, ('log', {'type': Path}), ('--exit-code', {'type': int, 'default': 0}))
    options = parser.parse_args()
    try:
        options.run(options)
    except (OSError, RuntimeError, ValueError, engine_lock.LockTimeout, engine_lock.OwnerGone) as error:
        say(str(error))
        return 1
    return 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
