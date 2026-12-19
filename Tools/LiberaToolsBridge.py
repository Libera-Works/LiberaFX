"""What the scripts that are still PowerShell need from Tools/liberatools (#315, docs/design/python-scripts.md). Not for use
by hand, and not for Python scripts: they import the package. Each stage of #315 deletes the commands nobody calls any more.

Results go to stdout (lists and records as JSON), messages to stderr. Exit 1 = it failed, the message says why."""
import argparse
import dataclasses
import json
import sys
from pathlib import Path

from liberatools import engine_lock, test_skips, ue_automation_log


def say(text: str) -> None:
    print(text, file=sys.stderr, flush=True)


def show(value) -> None:
    print(json.dumps(value))   # ASCII only: PowerShell reads it with the console's code page


def lock_enter(options) -> None:
    """Takes the lock for the calling script and prints whose it is: the value of LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE>."""
    locks = engine_lock.EngineLocks(options.owner_pid, say)
    print(locks.enter(options.engine, options.purpose))


def ue_log(options) -> None:
    lines = test_skips.read_log(options.log) if options.log.is_file() else []
    outcome = ue_automation_log.read_automation_log(lines, options.exit_code)
    row = {''.join(part.capitalize() for part in name.split('_')): value for name, value in dataclasses.asdict(outcome).items()}
    skipped = [{'Test': skip.test, 'Condition': skip.condition, 'Reason': skip.reason} for skip in outcome.skipped]
    show({**row, 'Completed': len(outcome.completed), 'Skipped': skipped})


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)

    def command(name: str, run, *arguments: tuple) -> None:
        sub = commands.add_parser(name, description=run.__doc__)
        sub.set_defaults(run=run)
        for names, settings in arguments:
            sub.add_argument(*names.split(), **settings)
    command('lock-enter', lock_enter, ('engine', {}), ('--owner-pid', {'type': int, 'required': True}), ('--purpose', {'required': True}))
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
