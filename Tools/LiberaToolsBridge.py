"""What the scripts that are still PowerShell need from Tools/liberatools (#315, docs/design/python-scripts.md). Not for use
by hand, and not for Python scripts: they import the package. Each stage of #315 deletes the commands nobody calls any more.

Results go to stdout, messages to stderr. Exit 1 = it failed, the message says why. Checked by Test-EngineLockSlots.py, case bridge."""
import argparse
import sys

from liberatools import engine_lock


def say(text: str) -> None:
    print(text, file=sys.stderr, flush=True)


def lock_enter(options) -> None:
    """Takes the lock for the calling script and prints whose it is: the value of LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE>."""
    locks = engine_lock.EngineLocks(options.owner_pid, say)
    print(locks.enter(options.engine, options.purpose))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)

    def command(name: str, run, *arguments: tuple) -> None:
        sub = commands.add_parser(name, description=run.__doc__)
        sub.set_defaults(run=run)
        for names, settings in arguments:
            sub.add_argument(*names.split(), **settings)
    command('lock-enter', lock_enter, ('engine', {}), ('--owner-pid', {'type': int, 'required': True}), ('--purpose', {'required': True}))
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
