"""One call of Select-Tests on one commit, and what came out of it, test by test. Test names: liberatools/test_names.py."""
import contextlib
import dataclasses
import itertools
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path

from .. import engine_lock, engine_run, fixture_cache, memory_watch, processes, test_skips, ue_automation_log
from ..suite_run import PROGRESS
from ..test_names import KIND_SUITES
from . import build, git, kept, landing, store
from .store import CannotRun, Ci

# Servers that every build of this user shares. Stopping them would break the builds of other agents.
_SHARED = ('mspdbsrv.exe', 'VBCSCompiler.exe', 'Unity.Licensing.Client.exe', 'conhost.exe')
# A lock that did not come free in time says nothing about the change (engine_lock.LockTimeout).
_LOCK_TIMEOUT = re.compile(r"Engine lock '[^']+' not taken after|The measuring lock waited")
_TELLING = re.compile(r'\bFAIL|\berror\b|Exception|Assertion|Result=\{Fail\}|CRASH|\btimeout\b', re.IGNORECASE)


@dataclasses.dataclass
class Item:
    """One failed test, or a suite that failed as a whole."""
    key: str
    suite: str
    tests: list[str]                                              # what to run to see it again
    excerpt: list[str]
    evidence: list[dict] = dataclasses.field(default_factory=list)
    verdict: str = ''                                             # 'intermittent', 'older' (fails without the requests too) or 'request'
    low: int = 0                                                  # it passes with this many requests ...
    high: int = 0                                                 # ... and fails with this many: the last one is the cause
    guess: str = ''
    proof: str = ''


@dataclasses.dataclass
class Result:
    commit: str
    log: Path
    failed: list[Item]
    passed: list[str]
    not_run: list[str]
    second_attempts: list[str] = dataclasses.field(default_factory=list)   # fixture steps that failed once, and how


def evidence(outcome: str, on: str, commit: str, log: Path | str = '') -> dict:
    return {'outcome': outcome, 'on': on, 'commit': git.short(commit), 'log': str(log)}


def suites_of(test: str) -> list[str]:
    kind, _, name = test.partition(':')
    return [name] if kind == 'suite' else ['native-ctest', 'native-fixture-ctest'] if kind == 'ctest' else [KIND_SUITES[kind]]


def _engine_suite(ci: Ci, tests: list[str]) -> bool:
    """Is a suite among them that needs an engine, such as suite:unreal-ship? It can be selected without any test of that engine.
    The commit in the CI's worktree says which do."""
    suites = (store.read_json(ci.worktree / 'Tools/test-impact.json') or {}).get('suites', {})
    return any(suites.get(test.removeprefix('suite:'), {}).get('engine') for test in tests if test.startswith('suite:'))


def joined(tests: list[str]) -> list[str]:
    """Without repeats; "every test of the kind" makes the single names of that kind unnecessary."""
    each = dict.fromkeys(tests)
    return [test for test in each if test.endswith(':*') or every(test) not in each]


def every(test: str) -> str:
    return test.partition(':')[0] + ':*'


# --- Programs --------------------------------------------------------------------------------------------------------------
def stop_wanted(ci: Ci, now: bool = False) -> bool:
    file = ci.root / 'stop'
    return file.exists() and (not now or file.read_text(encoding='utf-8').strip() == 'now')


def run_program(ci: Ci, command: list[str], log: Path, variables: dict[str, str] | None = None, watch: Callable[[], None] | None = None) -> int:
    """Runs a program in the CI's worktree to its end and returns its exit code. Meanwhile the runner goes on landing what is
    reviewed, and watch is called once a second. Output goes to the log, errors to <log>.err."""
    temporary = str(ci.root / 'tmp')
    # Build nodes of its own. An idle node that all builds share may work for this run and for the next build of an agent: stopping this run
    # would then leave a node that still works in the CI's folders, or stop one in the middle of somebody else's build.
    changes = {'MSBUILDDISABLENODEREUSE': '1', 'DOTNET_CLI_USE_MSBUILD_SERVER': '0',
               'TEMP': temporary, 'TMP': temporary, 'TMPDIR': temporary, 'UE-LocalDataCachePath': str(ci.root / 'ddc'),
               'LIBERAFX_PREVIEW_LOOPBACK_ONLY': '1', 'LIBERAFX_REQUIRE_NO_SKIPS': None, 'LIBERAFX_TEST_CAPTURES': None, 'PYTHONIOENCODING': 'utf-8'}
    if ci.give_up:
        changes['LIBERAFX_LOCK_GIVE_UP'] = str(ci.give_up)
    with open(log, 'wb') as output, open(f'{log}.err', 'wb') as errors:
        process = subprocess.Popen(command, cwd=ci.worktree, stdin=subprocess.DEVNULL, stdout=output, stderr=errors,
                                   env=engine_run.environment(engine_lock.compiles_first(), changes, variables or {}), **processes.hidden_window())
    ci.activity(child=process.pid)
    poll, started = ci.config.pollSeconds, time.monotonic()
    landed = started
    try:
        while True:
            if watch:
                watch()
            try:
                code = process.wait(min(1, poll))
                if code and ci.give_up and ci.give_up.exists():   # it gave its lock wait up, or failed and nobody wants to know
                    raise CannotRun('withdrawn', later=True)
                return code
            except subprocess.TimeoutExpired:
                pass
            if stop_wanted(ci, now=True):
                raise CannotRun('the runner was stopped', later=True)
            if time.monotonic() - started > ci.config.stepTimeoutMinutes * 60:
                raise CannotRun(f'no result after {ci.config.stepTimeoutMinutes} minutes')
            if time.monotonic() - landed >= 5 * poll:
                landing.land(ci)
                landed = time.monotonic()
    finally:
        if process.poll() is None:
            stop_program(process.pid)
            process.wait(20)
        ci.activity(child=0)


class Progress:
    """Tells each suite of a running Select-Tests as it ends, and keeps the logs of a red one then: if this process dies later,
    the next run would overwrite them."""

    def __init__(self, ci: Ci, step: Path, since: float):
        self.ci, self.step, self.since = ci, step, since
        self.rows, self.started = [], store.now()
        self.file = ci.work / PROGRESS
        self.file.unlink(missing_ok=True)

    def look(self) -> None:
        if not self.file.is_file():
            return
        lines = [line for line in self.file.read_text(encoding='utf-8').splitlines(keepends=True) if line.endswith('\n')]
        for row in map(json.loads, lines[len(self.rows):]):
            waited = f" ({row['MemoryWait']:.0f}s of it waiting for memory)" if row.get('MemoryWait') else ''
            if row['Status'] == 'FAIL':
                names = row['Failed']
                what = ', '.join(names[:8]) + (f' and {len(names) - 8} more' if len(names) > 8 else '') or row['Detail']
                self.ci.suite_ended(f"FAILED [{row['Suite']}] after {row['Seconds']:.0f}s{waited}: {what}")
                _copy_logs(self.ci, self.step, self.since)
            else:
                self.ci.suite_ended(f"{'passed' if row['Status'] == 'PASS' else 'skipped'} [{row['Suite']}]" + (f" after {row['Seconds']:.0f}s{waited}" if row['Seconds'] else ''))
            self.rows.append(row)

    def results(self, commit: str) -> dict:
        """As Select-Tests writes them at its end, for the suites that have ended."""
        return {'started': self.started, 'commit': commit, 'suites': self.rows,
                'failedTests': {row['Suite']: row['Failed'] for row in self.rows if row['Failed']}}


def stop_program(pid: int) -> None:
    """With everything it started."""
    processes.stop_tree(pid, keep=_SHARED)


def _selector(ci: Ci) -> list[str]:
    script = ci.worktree / 'Tools/Select-Tests.py'
    if not script.is_file():
        raise CannotRun('this commit is from before Tools/Select-Tests.py: rebase it')
    return [sys.executable, str(script)]


def tail(*logs: Path | str, count: int = 5) -> list[str]:
    """The last lines of the logs together, without empty ones."""
    return [line.rstrip() for log in map(Path, logs) if log.is_file() for line in test_skips.read_log(log) if line.strip()][-count:]


def select(ci: Ci, base: str, head: str, *more: str) -> dict:
    """What Select-Tests picks for <base>..<head>: 'tests' as names, 'why' (for the guess). Read with the rules that are in the
    CI's worktree now."""
    answer, log = ci.root / 'tmp' / f'selection-{os.getpid()}.json', ci.root / 'tmp' / f'selection-{os.getpid()}.log'
    answer.unlink(missing_ok=True)
    code = run_program(ci, [*_selector(ci), '--base', base, '--head', head, '--no-uncommitted', '--selection-json', str(answer), *more], log)
    data = store.read_json(answer)
    if code or not data:
        raise CannotRun(f'Select-Tests could not select the tests of {git.short(base)}..{git.short(head)} (exit {code}): '
                        + ' / '.join(tail(log, f'{log}.err')))
    names = [f'{kind}:{name}' for kind, some in data['tests'].items() for name in some]
    return {'tests': [f'suite:{suite}' for suite in data['suites']] + names, 'why': data['why']}


def check(ci: Ci, commit: str, log: Path) -> tuple[int, list[str], list[str]]:
    """Select-Tests --check on a commit: its exit code, its output, and the last lines of output and errors. Seconds, no build."""
    log.parent.mkdir(parents=True, exist_ok=True)
    build.set_worktree(ci, commit, log.parent)
    code = run_program(ci, [*_selector(ci), '--check'], log)
    return code, test_skips.read_log(log), tail(log, f'{log}.err', count=10)


SELECTOR = 'Tools/Select-Tests.py'
# All that Select-Tests reads besides git to check a commit and to select its tests.
SELECTOR_FILES = ('Tools', 'Core/tests/cmake', 'Plugins/Godot/Tests/smokes.json', 'Plugins/Unity/Editor/Tests/verifications.json')


@contextlib.contextmanager
def apart(ci: Ci, commit: str):
    """A function that runs the commit's own Select-Tests with some arguments and gives its exit code, output and errors. It works in a
    folder with its files alone, where git has the commit's list of files: seconds, no checkout, and the runner's worktree is left alone."""
    with tempfile.TemporaryDirectory(prefix='selector-', dir=ci.root, ignore_cleanup_errors=True) as name:
        folder = Path(name).resolve()
        index = folder / 'index'
        git.run(ci, 'read-tree', commit, index=index)
        git.extract(ci, commit, git.object_ids(ci, commit, SELECTOR_FILES), folder / 'files')
        clean = engine_run.environment({'GIT_DIR': ci.git_dir, 'GIT_WORK_TREE': None, 'GIT_INDEX_FILE': str(index), 'PYTHONIOENCODING': 'utf-8'})

        def run(*arguments: str) -> tuple[int, list[str], list[str]]:
            done = subprocess.run([sys.executable, '-B', str(folder / 'files' / SELECTOR), *arguments], cwd=folder / 'files', stdin=subprocess.DEVNULL,
                                  capture_output=True, text=True, encoding='utf-8', errors='replace', env=clean, **processes.hidden_window())
            return done.returncode, done.stdout.splitlines(), done.stderr.splitlines()
        yield run


# --- The tests of one commit -----------------------------------------------------------------------------------------------
_FIXTURE_CTEST = 'suite:native-fixture-ctest'


def run_tests(ci: Ci, commit: str, tests: list[str], step: Path, what: str) -> Result:
    """Runs the named tests on a commit in the CI's worktree. CannotRun: the run says nothing about the code."""
    # The selector belongs to the commit. Until batch 15 it leaves this suite out when the ctests named beside it read no fixtures
    # (run 20261222-203455), so the suite gets a call of its own then.
    single = any(test.startswith('ctest:') for test in tests) and every('ctest:') not in tests
    if _FIXTURE_CTEST not in tests or not single:
        return _run_tests(ci, commit, tests, step, what)
    first = _run_tests(ci, commit, [test for test in tests if test != _FIXTURE_CTEST], step, what)
    if first.failed:   # as after any failed suite: what is left has its turn later
        return dataclasses.replace(first, not_run=[*first.not_run, _FIXTURE_CTEST])
    then = _run_tests(ci, commit, [_FIXTURE_CTEST], step.with_name(f'{step.name}-fixture-ctest'), what)
    # The log of the one that has something to tell.
    return Result(commit, then.log if then.failed else first.log, then.failed, first.passed + then.passed, first.not_run + then.not_run,
                  first.second_attempts + then.second_attempts)


def _run_tests(ci: Ci, commit: str, tests: list[str], step: Path, what: str, built_anew: bool = False) -> Result:
    step.mkdir(parents=True)
    ci.log(f'{what} ({git.short(commit)}): {len(tests)} test name(s), log {step}')
    ci.activity(f'{what} ({git.short(commit)}), {len(tests)} test name(s)')
    build.set_worktree(ci, commit, step)
    kinds = {test.partition(':')[0] for test in tests}
    engines = [engine for engine in engine_lock.ENGINES if engine in kinds]
    if 'unreal' in engines:
        build.connect_unreal(ci)
    store.write_text(step / 'tests.txt', '\n'.join(tests))
    kept.write_settings(ci, step)
    command = [*_selector(ci), '--run', '--tests', f"@{step / 'tests.txt'}", '--work-root', str(ci.work)]
    places = {'godot': ['--godot-build-dir', ci.config.godotBuildDir], 'unity': ['--unity-project', ci.config.unityProject],
              'unreal': ['--unreal-project', ci.config.unrealProject]}
    if engines or _engine_suite(ci, tests):
        command += ['--include-engines', *itertools.chain.from_iterable(places[engine] for engine in engines)]
    results = ci.work / 'test-timing.json'
    results.unlink(missing_ok=True)
    # The suites' own logs stay in the work folder between runs; only those of this run are copied below.
    build.remove_folder(ci, ci.work / 'logs')
    for engine in engines:
        build.start_attempt(ci, engine, commit)
    started, log = time.time(), step / 'select.log'
    progress = Progress(ci, step, started)
    try:
        # Every run judges by the same rules. Select-Tests refuses a skip only in a run with engine tests; a suite that failed for a
        # skip would pass when it runs again alone (run 20261223-151705).
        code = run_program(ci, command, log, {'LIBERAFX_KEEP_ENGINES': '1', 'LIBERAFX_REQUIRE_NO_SKIPS': '1'}, progress.look)
    except CannotRun:
        progress.look()
        _copy_logs(ci, step, started)
        # Stopped: the suites that had ended still count for a later candidate (kept.py), those of an engine only with a build
        # that belongs to the commit.
        ended = {row['Suite'] for row in progress.rows}
        untrusted = [engine for engine in engines if engine in ended and build.untrusted(ci, engine, commit, started)]
        store.write_json(step / 'results.json', {**progress.results(commit), 'untrusted': untrusted})
        raise
    progress.look()
    _copy_logs(ci, step, started)

    data = store.read_json(results)
    if not data or data['commit'] != commit:
        raise CannotRun(f'Select-Tests wrote no result for this commit (exit {code}): ' + ' / '.join(tail(log, f'{log}.err')))
    store.write_json(step / 'results.json', data)
    result, complete = read_results(data, commit, tests, step)
    if code and not result.failed:
        raise CannotRun(f'Select-Tests ended with {code} but no suite failed; see {step}')

    # Were these tests run with binaries of this commit? A suite that failed as a whole may have failed in its build.
    stale = {}
    for engine in engines:
        if engine in complete or any(item.suite == engine and item.key != f'suite:{engine}' for item in result.failed):
            if why := build.untrusted(ci, engine, commit, started):
                stale[engine] = why
    if stale:
        text = '; '.join(f'{engine}: {why}' for engine, why in stale.items())
        store.write_json(step / 'results.json', {**data, 'untrusted': list(stale)})
        if built_anew:
            raise CannotRun(f'the build does not belong to the commit, also after building from nothing: {text}')
        ci.log(f'Stale build, the run does not count ({text}). Building from nothing.')
        for engine in stale:
            build.clear(ci, engine)
        return _run_tests(ci, commit, tests, step.with_name(f'{step.name}-clean'), f'{what}, built from nothing', built_anew=True)
    # After the check of the builds: what did pass counts for the next candidate.
    if result.not_run and not result.failed:
        raise CannotRun(f"not run although Select-Tests passed: {', '.join(result.not_run)}")
    first = ', '.join(item.key for item in result.failed[:5])
    ci.log(f'  {len(result.passed)} passed, {len(result.failed)} failed' + (f': {first}' if first else '')
           + (f', {len(result.not_run)} not run' if result.not_run else ''))
    for text in result.second_attempts:
        ci.log(f'  A fixture step passed only at the second attempt: {text}')
    return result


def read_results(data: dict, commit: str, tests: list[str], step: Path) -> tuple[Result, set[str]]:
    """The result, and the suites whose every test ran: those that passed, and those whose failed tests are known."""
    items: list[Item] = []
    rows = [row for row in data['suites'] if row['Suite'] not in data.get('untrusted', ())]
    complete = {row['Suite'] for row in rows if row['Status'] == 'PASS'}
    for row in rows:
        suite = row['Suite']
        if row['Status'] != 'FAIL' or row['Detail'].startswith('cancelled:'):
            continue
        logs = [step / 'logs' / f'{suite}.log', step / 'logs' / f'{suite}.err.log', step / 'select.log']
        if any(_LOCK_TIMEOUT.search(line) for log in logs if log.is_file() for line in test_skips.read_log(log)):
            raise CannotRun(f'[{suite}] an engine lock was not free in time', later=True)
        if stop := memory_stop(step, suite):
            # Run again, unless the editor itself took the memory: that would come back in every run, so somebody has to look.
            raise CannotRun(f'[{suite}] not judged, the machine ran out of memory: {stop}', later=memory_watch.OWN_FAULT not in stop)
        if names := data['failedTests'].get(suite):
            items += [Item(name, suite, [name], _excerpt(step, suite, name)) for name in names]
            # These runners go on after a failure, so their other tests passed. An Unreal editor that crashed did not.
            if suite != 'unreal' or unreal_ran_all(step / 'unreal'):
                complete.add(suite)
        else:
            mine = [test for test in tests if suite in suites_of(test)]
            items.append(Item(f'suite:{suite}', suite, mine or [f'suite:{suite}'], [row['Detail'], *_excerpt(step, suite)]))
    there = {row['Suite'] for row in rows}
    failed = {item.key for item in items}
    result = Result(commit, step, items, [], [], [line.removeprefix(fixture_cache.SECOND_ATTEMPT) for line in _lines_of(step, 'fixtures-regen')
                                                  if line.startswith(fixture_cache.SECOND_ATTEMPT)])
    for test in tests:
        if test in failed:
            continue
        suites = suites_of(test)
        ran = [suite for suite in suites if suite in there]
        # ctest is two suites. When the run ended before the second one, nobody knows which of them this test is in.
        unknown = bool(items) and len(ran) < len(suites)
        # Green needs a suite that ran: a skipped one, or one missing from the results, never counts.
        good = any(suite in complete for suite in ran) and not any(suite in {item.suite for item in items} - complete for suite in ran)
        (result.passed if good and not unknown else result.not_run).append(test)
    return result, complete


def unreal_ran_all(folder: Path) -> bool:
    """Did every Unreal test of the run get to its end? Each editor log of the run must say so."""
    outcomes = [ue_automation_log.read_automation_log(test_skips.read_log(log)) for log in folder.glob('ue*.log')]
    return bool(outcomes) and all(not outcome.crash and 1 <= outcome.requested <= len(outcome.completed) for outcome in outcomes)


def memory_stop(step: Path, suite: str) -> str:
    """What an engine runner said when it stopped its editor for want of memory, or ''. Only in the part of an engine's suite: the tests
    of the runners print such lines too."""
    if suite.partition('-')[0] not in engine_lock.ENGINES:
        return ''
    return next((line.strip() for line in _lines_of(step, suite) if 'FAIL: ' in line and memory_watch.STOPPED in line), '')


def _lines_of(step: Path, suite: str) -> list[str]:
    """What a suite printed: its own log when it ran beside others, else its part of the run's."""
    own, lines = step / 'logs' / f'{suite}.log', []
    if own.is_file():
        lines = test_skips.read_log(own)
    elif (step / 'select.log').is_file():
        inside = False
        for line in test_skips.read_log(step / 'select.log'):
            if head := re.match(r'==> \[([^\]]+)\]', line):
                inside = head[1] == suite
            if inside:
                lines.append(line)
    return lines


def _excerpt(step: Path, suite: str, test: str = '') -> list[str]:
    """The lines that say what went wrong in a suite."""
    lines = _lines_of(step, suite)
    name = test.partition(':')[2]
    telling = [line for line in lines if _TELLING.search(line)]
    named = [line for line in telling if name and name in line]
    chosen = [line.strip() for line in (named or telling or lines) if line.strip()][-15:]
    return [line if len(line) <= 300 else line[:300] + ' ...' for line in chosen]


def _copy_logs(ci: Ci, step: Path, since: float) -> None:
    """Copies what this run wrote; the work folder is used again by the next one."""
    if (progress := ci.work / PROGRESS).is_file():
        shutil.copy2(progress, step)
    for source, target in (('logs', 'logs'), ('dotnet-results', 'dotnet'), ('godot/logs', 'godot'), ('unity/logs', 'unity'), ('ue-out', 'unreal'),
                           ('ue-ship', 'unreal-ship'), ('ue-single', 'unreal-single-files'), ('unity-compile', 'unity-compile'), ('fixtures/_logs', 'fixtures')):
        folder = ci.work / source
        # unity-compile has a folder for each Unity version and build, with the compiler's command lines (.rsp).
        for file in folder.rglob('*') if source == 'unity-compile' else folder.iterdir() if folder.is_dir() else ():
            if file.suffix not in ('.log', '.err', '.txt', '.json', '.rsp') or not file.is_file() or file.stat().st_mtime < since:
                continue
            copy = step / target / file.relative_to(folder)
            copy.parent.mkdir(parents=True, exist_ok=True)
            try:
                shutil.copy2(file, copy)
            except OSError as error:
                ci.log(f'Not copied: {file} ({error})')
    captures = ci.work / 'captures'
    if captures.is_dir() and captures.stat().st_mtime >= since and any(file.is_file() for file in captures.rglob('*')):
        shutil.copytree(captures, step / 'captures', dirs_exist_ok=True)
