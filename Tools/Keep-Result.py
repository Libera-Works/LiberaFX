"""Runs one long check, unless it was green before with the same checkout and the same files beside it (docs/design/local-ci.md, "Green results are kept").

  python Tools/Keep-Result.py --name ue-all --read fixtures=F:/work/fixtures --read engine=C:/UE/Engine/Build/Build.version --place work=F:/work -- <command ...>

For a script that runs steps of its own; Select-Tests and the .NET runner keep their results themselves. Every file of the checkout is in the key, and the
command, the variables, the tools, the system and each --read (a file or folder outside of the checkout, by content). Name everything else that the
command reads, above all the engine and its project: a folder is read without what engines and builds write into it. --place: a folder that lies elsewhere in another worktree.
--fills: a project that the command stages itself, so its state after the run counts.
The exit code is that of the command, 0 for a result that is taken over; its line starts with "KEPT". --all-fresh, or LIBERAFX_KEPT_RESULTS=fresh, always runs."""
import argparse
import subprocess
import sys
import time
from pathlib import Path

from liberatools import engine_run, kept_results, paths, processes


def named(text: str) -> tuple[str, str]:
    name, equals, path = text.partition('=')
    if not equals or not name.isalnum() or not path:
        raise argparse.ArgumentTypeError(f'{text}: write name=path')
    return name, path


def run(command: list[str]) -> tuple[int, bool]:
    """The exit code, and whether a check was skipped."""
    process, skipped = subprocess.Popen(command, cwd=paths.REPOSITORY, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT), False
    for line in process.stdout:
        skipped |= b'LIBERA-SKIP' in line
        sys.stdout.buffer.write(line)
        sys.stdout.buffer.flush()
    return engine_run.signed(process.wait()), skipped


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    parser.add_argument('--name', required=True)
    parser.add_argument('--all-fresh', action='store_true')
    for option in ('--read', '--place', '--fills'):
        parser.add_argument(option, action='append', type=named, default=[])
    parser.add_argument('command', nargs=argparse.REMAINDER)
    options = parser.parse_args()
    command = options.command[1:] if options.command[:1] == ['--'] else options.command
    if not command:
        parser.error('no command')
    mode, suite, store = 'fresh' if options.all_fresh and kept_results.mode() != 'off' else kept_results.mode(), f'step-{options.name}', kept_results.Store()
    places = kept_results.Places(repo=paths.REPOSITORY, **dict(options.place + options.fills))

    def key() -> tuple[dict[str, str], dict[str, str]] | None:
        try:
            return kept_results.whole_checkout(paths.REPOSITORY, [subprocess.list2cmdline(command)], places, dict(options.read)), kept_results.contents(dict(options.fills))
        except kept_results.Unknown as error:
            print(f'NOT KEPT {options.name}: {error}')
            return None
    before = key() if mode != 'off' else None
    if before and mode != 'fresh':
        if kept := store.find(suite, before[0], before[1].get):
            print(f'KEPT {options.name}: {kept.text()}')
            return 0
        print(f'No earlier result of {options.name} fits, {store.why_not(suite, before[0], before[1].get)}')
    begin = time.time()
    code, skipped = run(command)
    if before and code:
        store.forget(suite)
    elif before and skipped:
        print(f'NOT KEPT {options.name}: it skipped a check')
    elif before and (after := key()):
        if after[0] == before[0]:
            store.keep(suite, *after, kept_results.Kept(kept_results.commit_of(paths.REPOSITORY), begin, time.time() - begin))
        else:
            print(f'NOT KEPT {options.name}: something that it reads changed while it ran')
    return code


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
