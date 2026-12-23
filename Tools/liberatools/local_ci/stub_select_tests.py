"""Stands in for Tools/Select-Tests.py in the throw-away repositories of Tools/Test-LocalCi.py: the same arguments and result files,
no engines. Every features/<name>.txt is a feature with one test, godot:<name> (dotnet:--<name> for a name starting with "net");
its text decides what the test does:
  BROKEN fails    FLAKY fails the first time only    SUITE fails without naming the test    SLEEP <s> takes that long
  everything.txt selects every godot test at once (godot:*), and a file under files/ that no rule knows, both kinds.
  GATE its n-th run waits for the file stub-state/go-<n>
  LINGER <s> the run goes on that long after the last suite has ended
  CLASH fails when another feature says CLASH too    NORESULT ends without a result file    LOCK the engine lock was busy
  skips.txt selects the suite unity-compile, which then skips something. As in the real one that fails where no skip is allowed:
  with LIBERAFX_REQUIRE_NO_SKIPS=1, which --include-engines sets.
  MEMORY the editor was stopped because the memory of the machine was used up; OWNMEMORY: by itself
--check: every file under files/ must be named in Tools/owned.txt, and none may be a .ps1; CRASH in it breaks the check itself and CRASHONCE does so once.
The suite native-fixture-ctest is left out beside single ctests, as by the real one until batch 15, and docs-links once when stub-state/drop is there.
BROKEN in prepare.txt: the fixtures, which run before every other suite, fail. FLAKY: one of their steps passes only at its second attempt."""
import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]


def git(*arguments: str) -> list[str]:
    return subprocess.run(['git', '-C', str(REPOSITORY), *arguments], capture_output=True, text=True, check=True).stdout.splitlines()


def text_of(path: Path) -> str:
    return path.read_text(encoding='utf-8') if path.is_file() else ''


def first_time(mark: Path) -> bool:
    there = mark.exists()
    mark.parent.mkdir(parents=True, exist_ok=True)
    mark.touch()
    return not there


def check() -> int:
    owned = text_of(REPOSITORY / 'Tools/owned.txt').splitlines()
    root = next(folder.parent for folder in (REPOSITORY.parent, REPOSITORY) if folder.name.startswith('selector-') or folder == REPOSITORY)   # the CI's
    if 'CRASH' in owned or 'CRASHONCE' in owned and first_time(root / 'check-crashed'):
        raise RuntimeError('the list cannot be read')
    print('Ownership check: some tracked files.')
    orphans = [path for path in git('ls-files', 'files') if path not in owned]
    scripts = [path for path in git('ls-files', 'files') if path.endswith('.ps1')]
    if orphans:
        print(f'FAIL: {len(orphans)} file(s) belong to no feature:', *(f'  {path}' for path in orphans), sep='\n')
    if scripts:
        print(f'FAIL: {len(scripts)} script(s) run on one system only:', *(f'  {path} (a script for one system; write it in Python)' for path in scripts), sep='\n')
    if orphans or scripts:
        return 1
    print('OK: every file belongs to a feature.')
    return 0


def select(base: str, head: str, answer: Path) -> int:
    json.loads(text_of(REPOSITORY / 'Tools/test-impact.json'))   # as the real one, which needs it
    tests, why, suites = {}, [], []
    for path in git('diff', '--name-only', f'{base}...{head}'):
        if path == 'skips.txt':
            suites.append('unity-compile')
        if path == 'everything.txt' or path.startswith('files/'):
            for kind in ('godot', 'dotnet') if path.startswith('files/') else ('godot',):
                tests.setdefault(kind, []).append('*')
        if not (feature := re.fullmatch(r'features/(.+)\.txt', path)):
            continue
        kind, name = ('dotnet', f'--{feature[1]}') if feature[1].startswith('net') else ('godot', feature[1])
        tests.setdefault(kind, []).append(name)
        why.append({'reason': f'[runtime] {feature[1]} (all tests)', 'files': [path], 'tests': {kind: [name]}})
    answer.write_text(json.dumps({'suites': suites, 'tests': tests, 'why': why}), encoding='utf-8')
    return 0


def build_godot(folder: Path, state: Path) -> None:
    """The binary is written again only when the source changed, as a real build tool does. stub-state/stuck makes it miss that
    until the build folder is deleted."""
    library = next(folder.glob('*liberafx_godot.*'), None)
    source = text_of(REPOSITORY / 'Plugins/Godot/src/extension.cpp')
    if library and (text_of(library) == source or (state / 'stuck').exists()):
        return
    folder.mkdir(parents=True, exist_ok=True)
    name = 'liberafx_godot.dll' if sys.platform == 'win32' else 'libliberafx_godot.dylib' if sys.platform == 'darwin' else 'libliberafx_godot.so'
    (folder / name).write_text(source, encoding='utf-8')


class Suites:
    def __init__(self, commit: str, work: Path, state: Path):
        self.commit, self.work, self.state = commit, work, state
        self.rows: list[dict] = []
        self.failed: dict[str, list[str]] = {}

    def add(self, suite: str, fails: bool, failed: list[str] | None = None, waited: int = 0) -> None:
        self.rows.append({'Suite': suite, 'Status': 'FAIL' if fails else 'PASS', 'Seconds': 1, 'LockWait': 0, 'MemoryWait': waited, 'Detail': f'[{suite}] exited with 1' if fails else ''})
        with open(self.work / 'progress.jsonl', 'a', encoding='utf-8') as file:   # as liberatools/suite_run.py does
            file.write(json.dumps({**self.rows[-1], 'Failed': failed or []}) + '\n')

    def run(self, suite: str, tests: list[str]) -> bool:
        print(f'==> [{suite}] stub')
        failed, whole, waited = [], False, 0
        for test in tests:
            name = test.partition(':')[2].lstrip('-')
            text = text_of(REPOSITORY / f'features/{name}.txt')
            if 'SLOTS' in text:
                print(f"LIBERAFX_COMPILES_FIRST={os.environ.get('LIBERAFX_COMPILES_FIRST')} LIBERAFX_ENGINE_SLOTS={os.environ.get('LIBERAFX_ENGINE_SLOTS')}", flush=True)
            if 'NODES' in text:
                print(*(f'{name}={os.environ.get(name)}' for name in ('MSBUILDDISABLENODEREUSE', 'DOTNET_CLI_USE_MSBUILD_SERVER')))
            if nap := re.search(r'SLEEP (\d+)', text):
                time.sleep(int(nap[1]))
            if 'GATE' in text:
                number = next(number for number in range(1, 99) if first_time(self.state / f'{name}-run-{number}'))
                deadline = time.monotonic() + 120
                while not (self.state / f'go-{number}').exists() and time.monotonic() < deadline:
                    time.sleep(0.05)
            if 'NORESULT' in text:
                sys.exit(1)
            if 'LOCK' in text:
                print("Engine lock 'godot' not taken after 240 minutes: busy")
            if 'MEMORY' in text and not (self.state / 'enough-memory').exists():
                waited = 300
                print('FAIL: the editor was stopped because the machine was nearly out of memory (40.0 GB of RAM and 13.0 GB of commit free): the process held '
                      f"{'54.0 GB in X, far more than usual (15.0 GB)' if 'OWNMEMORY' in text else '3.0 GB in X'} (log: ue.log)")
            if 'SUITE' in text:
                print('error: the build failed')
            whole = whole or any(word in text for word in ('LOCK', 'SUITE')) or 'MEMORY' in text and not (self.state / 'enough-memory').exists()
            bad = 'BROKEN' in text or 'FLAKY' in text and first_time(self.state / f'flaky-{name}') or \
                'CLASH' in text and any('CLASH' in text_of(other) for other in (REPOSITORY / 'features').glob('*.txt') if other.stem != name)
            # What run-unity-verifications.py leaves beside a verification's log.
            logs = self.work / 'unity/logs'
            logs.mkdir(parents=True, exist_ok=True)
            (logs / f'{name}.Run.{name}-result.txt').write_text(f'the numbers of {self.commit}', encoding='utf-8')
            print(f'FAIL {name} is broken' if bad else f'PASS {name}')
            failed += [test] if bad else []
        self.add(suite, bool(failed) or whole, [] if whole else failed, waited)
        if failed and not whole:
            self.failed[suite] = failed
        return not failed and not whole

    def whole(self, suite: str, skipped: bool, fails: bool = False) -> None:
        """A suite without test names, with the files the real ones leave."""
        self.add(suite, fails)
        if skipped:
            self.rows[-1]['Status'] = 'SKIP'
            return
        for file in {'unreal-ship': ['ue-ship/build.log'], 'unity-compile': ['unity-compile/6000.3/player/A.rsp', 'unity-compile/6000.3/player/A.dll']}.get(suite, []):
            (self.work / file).parent.mkdir(parents=True, exist_ok=True)
            (self.work / file).write_text(suite, encoding='utf-8')


def run(options: argparse.Namespace) -> int:
    names, commit, work = text_of(Path(options.tests[1:])).split(), git('rev-parse', 'HEAD')[0], options.work_root
    state = work.parent / 'stub-state'
    work.mkdir(parents=True, exist_ok=True)
    with open(work / 'calls.log', 'a', encoding='utf-8') as calls:
        calls.write(f"{commit} {','.join(names)}\n")
    if options.godot_build_dir:
        build_godot(options.godot_build_dir, state)
    suites = Suites(commit, work, state)
    if 'BROKEN' in text_of(REPOSITORY / 'prepare.txt'):
        print('==> [fixtures-regen] stub\nerror: no fixtures')
        suites.add('fixtures-regen', True)
    else:
        if 'FLAKY' in text_of(REPOSITORY / 'prepare.txt'):
            print('==> [fixtures-regen] stub\nPASSED ONLY AT THE SECOND ATTEMPT: --sparks sparks (exit 5 at the first; log: 07.log)')
            suites.add('fixtures-regen', False)
        for suite, kind in (('dotnet-smoke', 'dotnet:'), ('native-ctest', 'ctest:'), ('godot', 'godot:')):
            mine = [name for name in names if name.startswith(kind)]
            if f'{kind}*' in mine:
                there = sorted(file.stem for file in (REPOSITORY / 'features').glob('*.txt'))
                mine = [f'godot:{name}' for name in there if not name.startswith('net')] if suite == 'godot' else \
                    [f'dotnet:--{name}' for name in there if name.startswith('net')]
            if mine and not suites.run(suite, mine):
                break   # the real one stops at the first suite that fails, too
        known = json.loads(text_of(REPOSITORY / 'Tools/test-impact.json'))['suites']
        for suite in (name.removeprefix('suite:') for name in names if name.startswith('suite:')):
            if suite == 'native-fixture-ctest' and any(name.startswith('ctest:') for name in names):
                continue
            if suite == 'docs-links' and (state / 'drop').exists():
                (state / 'drop').unlink()
                continue
            strict = options.include_engines or os.environ.get('LIBERAFX_REQUIRE_NO_SKIPS') == '1'
            suites.whole(suite, skipped=bool(known[suite].get('engine')) and not options.include_engines,
                         fails=suite == 'unity-compile' and strict and (REPOSITORY / 'skips.txt').is_file())
    if naps := [int(nap[1]) for file in (REPOSITORY / 'features').glob('*.txt') if (nap := re.search(r'LINGER (\d+)', text_of(file)))]:
        time.sleep(max(naps))
    (work / 'test-timing.json').write_text(json.dumps({'commit': commit, 'suites': suites.rows, 'failedTests': suites.failed}), encoding='utf-8')
    return int(any(row['Status'] == 'FAIL' for row in suites.rows))


parser = argparse.ArgumentParser()
for flag in ('--check', '--no-uncommitted', '--run', '--include-engines'):
    parser.add_argument(flag, action='store_true')
for option in ('--base', '--head', '--tests', '--unity-project', '--unreal-project', '--features-path'):
    parser.add_argument(option)
for option in ('--selection-json', '--work-root', '--godot-build-dir'):
    parser.add_argument(option, type=Path)
given = parser.parse_args()
sys.exit(check() if given.check else select(given.base, given.head, given.selection_json) if given.selection_json else run(given))
