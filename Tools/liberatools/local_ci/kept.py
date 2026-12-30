"""retest = affected: the tests of a candidate that need not run, because they passed on an earlier candidate and nothing in the
difference between the two selects them (#313, 2026-12-22).

The evidence is what the runs left in runs/: tests.txt and results.json of every step that tested a whole candidate. The newest
step that has a verdict for a test decides, so a chain of repairs is always compared with the commit on which the test really ran.
In any doubt a test runs."""
import dataclasses
import json
import os
import re
import time
from collections.abc import Iterable, Iterator
from pathlib import Path

from .. import paths
from ..questions import with_questions
from . import git, store, tests
from .store import CannotRun, Ci

MAX_AGE = 24 * 3600   # seconds
SETTINGS = 'settings.json'
_STEP = re.compile(r'\d+-candidate(-fixture-ctest)?(-clean)?')
_FEATURES = 'Tools/test-features.json'
# Select-Tests names the checks of these files, but they decide how every test is built, chosen or judged.
_JUDGES = re.compile(r'Tools/(liberatools/.*|(Select-Tests|LocalCi|Invoke-WithEngineLock)\.py|test-impact\.json|test-skip-allowlist\.json)'
                     r'|\.agents/skills/liberafx-local-test-suites/scripts/.*|\.github/.*|(.*/)?\.gitattributes'
                     r'|(.*/)?(CMakeLists\.txt|[^/]*\.(cmake|csproj|props|targets|slnx?|Build\.cs|Target\.cs))')


@dataclasses.dataclass
class Kept:
    test: str
    run: str            # the step that passed, <run>/<step>
    commit: str
    but: list[str]      # of "every test of the kind": those that run again


@dataclasses.dataclass
class _Step:
    path: Path
    commit: str
    passed: list[str]
    open: list[str]     # failed, not run, or without a result that counts


# --- Settings ----------------------------------------------------------------------------------------------------------------
def _settings_files(ci: Ci) -> tuple[dict[str, str], list[Path]]:
    """The paths of the engines on this machine, and the files that say which engines these are."""
    file = Path(os.environ.get('LIBERAFX_LOCAL_TEST_PATHS') or paths.WORKSPACE / 'local-test-paths.json')
    named = {**paths.ENGINE_ROOTS, **(store.read_json(file) or {})}
    programs = [Path(place) if Path(place).is_file() else Path(place, 'Engine/Build/Build.version') for place in map(str, named.values())]
    return named, [program for program in programs if program.is_file()]


def _settings(ci: Ci) -> dict:
    """What decides about a test besides its commit."""
    named, programs = _settings_files(ci)
    variables = {name: value for name, value in sorted(os.environ.items())
                 if name == 'GODOT_CPP_DIR' or name.startswith('LIBERAFX_') and not name.startswith(('LIBERAFX_LOCK_', 'LIBERAFX_CI_'))}
    own = {name: getattr(ci.config, name) for name in ('worktree', 'work', 'godotBuildDir', 'unityProject', 'unrealProject')}
    return {'engines': named, 'programs': {str(file): [file.stat().st_mtime, file.stat().st_size] for file in programs}, 'variables': variables, 'ci': own}


def write_settings(ci: Ci, step: Path) -> None:
    store.write_json(step / SETTINGS, _settings(ci))


def _same_settings(ci: Ci, step: Path, started: float) -> bool:
    if (step / SETTINGS).is_file():
        return store.read_json(step / SETTINGS) == json.loads(json.dumps(_settings(ci)))
    # A run from before this file was written: nothing that it would hold may have changed since.
    named = Path(os.environ.get('LIBERAFX_LOCAL_TEST_PATHS') or paths.WORKSPACE / 'local-test-paths.json')
    known = [file for file in (ci.root / 'config.json', named) if file.is_file()] + _settings_files(ci)[1]
    return all(file.stat().st_mtime < started for file in known)


# --- Earlier candidates ------------------------------------------------------------------------------------------------------
def _steps(ci: Ci) -> Iterator[_Step]:
    """Every step that tested a candidate in the last day, newest first."""
    for run in sorted((ci.root / 'runs').iterdir(), reverse=True):
        try:
            begun = time.mktime(time.strptime(run.name[:15], '%Y%m%d-%H%M%S'))
        except ValueError:
            continue
        if time.time() - begun > 2 * MAX_AGE:   # a run may go on for hours: each step below has its own time
            return
        for path in sorted(run.iterdir(), reverse=True):
            if not _STEP.fullmatch(path.name) or not (path / 'tests.txt').is_file():
                continue
            names = (path / 'tests.txt').read_text(encoding='utf-8').split()
            yield _read(ci, path, names) or _Step(path, '', [], names)


def _read(ci: Ci, path: Path, names: list[str]) -> _Step | None:
    """None: this step says nothing that counts."""
    data = store.read_json(path / 'results.json')
    if not data or not git.resolve(ci, data['commit']):
        return None
    started = store.seconds(data['started']) if 'started' in data else (path / 'tests.txt').stat().st_mtime
    if time.time() - started > MAX_AGE or not _same_settings(ci, path, started):
        return None
    # A suite whose engine was stopped for want of memory has no verdict; the others of that run have theirs.
    stopped = [row['Suite'] for row in data['suites'] if row['Status'] == 'FAIL' and tests.memory_stop(path, row['Suite'])]
    data = {**data, 'untrusted': [*data.get('untrusted', ()), *stopped]}
    try:
        result, _ = tests.read_results(data, data['commit'], names, path)
    except CannotRun:
        return None
    return _Step(path, data['commit'], result.passed, [test for item in result.failed for test in item.tests] + result.not_run)


# --- What the difference touches -----------------------------------------------------------------------------------------------
def _feature_tests(text: str) -> set[str]:
    return {f'{kind}:{name}' for feature in with_questions(json.loads(text))['features'] for kind, names in feature.get('tests', {}).items() for name in names}


def _touched(ci: Ci, before: str, after: str) -> list[str] | None:
    """What Select-Tests picks for everything in which the two trees differ, also what only the older one has, and every test that
    the older one does not have: it cannot have passed there, whatever ran (#541). None: every test."""
    changed = git.run(ci, 'diff-tree', '-r', '--name-only', '--no-renames', before, after).lines
    if not changed:
        return []
    if any(map(_JUDGES.fullmatch, changed)):
        return None
    # Select-Tests compares with the merge base. A commit with the new tree on top of the old one makes that the old one.
    head = git.rewritten(ci, after, git.line(ci, 'rev-parse', f'{after}^{{tree}}'), before)
    try:
        found = tests.select(ci, before, head)['tests']
        if _FEATURES in changed:   # a file may have changed its feature: the tests of the old one count too, and so does every new test
            old, new = (git.run(ci, 'show', f'{commit}:{_FEATURES}').out.decode('utf-8-sig') for commit in (before, after))
            file = ci.root / 'tmp' / f'features-{os.getpid()}.json'
            store.write_text(file, old)
            # Not the "every test" of a file that was in no feature: the new list says where it belongs.
            found += [test for test in tests.select(ci, before, head, '--features-path', str(file))['tests'] if test != tests.every(test)]
            found += sorted(_feature_tests(new) - _feature_tests(old))
        found += git.new_tests(ci, before, after)
        return tests.joined(found)
    except (CannotRun, RuntimeError, ValueError, LookupError, TypeError, AttributeError) as error:
        ci.log(f'  Everything runs: no selection for {git.short(before)}..{git.short(after)}: {error}')
        return None


# --- The answer ----------------------------------------------------------------------------------------------------------------
def concerns(test: str, others: Iterable[str]) -> bool:
    """Is the test among the others, by its own name, as one of its kind, or as a group of Unreal tests or a member of one?"""
    return any(other in (test, tests.every(test)) or test.startswith('unreal:') and (other.startswith(f'{test}.') or test.startswith(f'{other}.'))
               for other in others)


def sort_out(ci: Ci, commit: str, wanted: list[str]) -> tuple[list[str], list[Kept]]:
    """The tests of wanted that run on this candidate, and those whose earlier pass counts. The CI's worktree
    is on the candidate."""
    needed, settled, kept = [], set(), {}
    touched: dict[str, list[str] | None] = {}   # commit -> what differs since then

    def known(test: str) -> bool:
        return test in settled or tests.every(test) in settled
    for step in _steps(ci):
        if all(map(known, wanted)):
            break
        needed += [test for test in step.open if not known(test)]
        fresh = [test for test in step.passed if not known(test)]
        settled_before = set(settled)
        settled.update(step.open)
        if fresh and step.commit not in touched:
            touched[step.commit] = _touched(ci, step.commit, commit)
        hits = touched.get(step.commit)
        for test in fresh:
            settled.add(test)
            if hits is None or concerns(test, hits):
                needed.append(test)
                continue
            kept[test] = Kept(test, f'{step.path.parent.name}/{step.path.name}', step.commit, [])
            if test == tests.every(test):   # of the kind only some: those a newer step settled are not this step's business
                needed += [hit for hit in hits if tests.every(hit) == test and hit not in settled_before]
    # Every name again, against what this candidate wants: a removed request's tests are not wanted, or not there, any more.
    needed = list(dict.fromkeys(needed))
    run = [test for test in wanted if not (test in kept or tests.every(test) in kept) or concerns(test, needed)]
    run += [test for test in needed if tests.every(test) in wanted and git.test_exists(ci, commit, test)]
    run = tests.joined(run)
    left = []
    for test in wanted + [test for test in kept if test not in wanted and tests.every(test) in wanted]:
        if test in run or tests.every(test) in run:
            continue
        found = kept.get(test) or kept[tests.every(test)]
        # What ran, or passed, at another time than the rest of its kind has its own line.
        but = [own for own in dict.fromkeys([*run, *kept]) if own != test and tests.every(own) == test]
        left.append(dataclasses.replace(found, test=test, but=but))
    return run, left
