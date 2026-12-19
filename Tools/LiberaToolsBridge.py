"""What the scripts that are still PowerShell need from Tools/liberatools (#315, docs/design/python-scripts.md). Not for use
by hand, and not for Python scripts: they import the package. Each stage of #315 deletes the commands nobody calls any more.

Results go to stdout (lists and records as JSON), messages to stderr. Exit 1 = it failed, the message says why."""
import argparse
import dataclasses
import json
import sys
from pathlib import Path

from liberatools import crash_dialogs, engine_lock, test_captures, test_skips, ue_automation_log, unity_template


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


def crash_note(options) -> None:
    print(crash_dialogs.crash_note(options.exit_code))


def capture_open(options) -> None:
    """Prints the folder, an empty line when captures are off."""
    print(test_captures.open_capture(options.engine, options.test) or '')


def capture_complete(options) -> None:
    test_captures.complete_capture(options.folder, options.failed)


def capture_complete_all(options) -> None:
    test_captures.complete_all(options.engine, options.failed)


def capture_summary(options) -> None:
    show(test_captures.capture_summary(options.root))


def skips(options) -> None:
    show(skip_rows(test_skips.find_skips(test_skips.read_log(options.log), options.test) if options.log.is_file() else []))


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


def unity_seed(options) -> None:
    unity_template.seed_project(options.unity_exe, options.repo, options.project, options.native_dll, options.rebuild, options.max_age_days)


def unity_packages(options) -> None:
    show([{'Name': name, 'Version': version} for name, version in unity_template.added_packages(options.editor).items()])


def unity_check_warmup(options) -> None:
    """After a warm-up: when the project came from a template and its import logged errors, marks the template broken."""
    errors = unity_template.import_errors(options.log)
    template = unity_template.mark_broken(options.project, errors) if errors else ''
    show({'Template': template, 'Error': errors[0] if errors else ''})


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)

    def command(name: str, run, *arguments: tuple) -> None:
        sub = commands.add_parser(name, description=run.__doc__)
        sub.set_defaults(run=run)
        for names, settings in arguments:
            sub.add_argument(*names.split(), **settings)
    owner = ('--owner-pid', {'type': int, 'required': True})
    engine, test, log = ('engine', {}), ('--test', {'default': ''}), ('log', {'type': Path})
    project, exit_code = ('--project', {'type': Path, 'required': True}), {'type': int, 'default': 0}
    command('lock-enter', lock_enter, engine, owner, ('--purpose', {'required': True}))
    command('lock-exit', lock_exit, engine, owner)
    command('lock-stop-waiters', lock_stop_waiters, ('pid', {'type': int, 'nargs': '+'}))
    command('no-crash-dialogs', no_crash_dialogs, ('--pid', {'type': int, 'required': True}))
    command('crash-note', crash_note, ('exit_code', {'type': int}))
    command('capture-open', capture_open, engine, test)
    command('capture-complete', capture_complete, ('folder', {'type': Path}), ('--failed', {'action': 'store_true'}))
    command('capture-complete-all', capture_complete_all, engine, ('--failed', {'nargs': '*', 'default': []}))
    command('capture-summary', capture_summary, ('root', {'type': Path}))
    command('skips', skips, log, test)
    command('unallowed-skips', unallowed_skips, engine)
    command('ue-log', ue_log, log, ('--exit-code', exit_code))
    command('unity-seed', unity_seed, project, ('--unity-exe', {'type': Path, 'required': True}), ('--repo', {'type': Path, 'required': True}),
            ('--native-dll', {'default': ''}), ('--rebuild', {'action': 'store_true'}), ('--max-age-days', {'type': float, 'default': 7}))
    command('unity-packages', unity_packages, ('--editor', {'default': ''}))
    command('unity-check-warmup', unity_check_warmup, project, log)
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
