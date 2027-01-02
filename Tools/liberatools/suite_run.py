"""Runs the suites a selection names (Tools/Select-Tests.py): the steps of Tools/test-impact.json in tier order, the suites
marked "parallel" side by side at the end, and test-timing.json with what came out of it."""
import concurrent.futures
import contextlib
import dataclasses
import datetime
import hashlib
import json
import locale
import os
import re
import shutil
import subprocess
import sys
import time
from collections.abc import Callable, Iterable
from pathlib import Path

from . import crash_dialogs, engine_lock, engine_run, files, fixture_cache, kept_results, paths, processes, test_captures, test_names, test_selection, test_skips, unity_groups
from .test_selection import ENGINE_VERSION_SUITES, Selection, unique

# One JSON line for each suite as it ends, for whoever watches the run (the local CI). test-timing.json comes at the very end.
PROGRESS = 'progress.jsonl'
NO_WAITS = {'LockWait': 0, 'MemoryWait': 0}   # seconds of a suite in which it tested nothing; its Seconds have them in
STEP_JOBS = max(2, min(8, (os.cpu_count() or 4) // 3))   # of a suite marked "sideBySide"
COLOURS = {'red': 31, 'green': 32, 'yellow': 33, 'cyan': 36, 'grey': 90}


def say(text: str = '', colour: str = '') -> None:
    shown = colour and sys.stdout.isatty() and (not processes.WINDOWS or {'WT_SESSION', 'TERM'} & set(os.environ))
    print(f'\x1b[{COLOURS[colour]}m{text}\x1b[0m' if shown else text, flush=True)


def slashes(path: Path | str | None) -> str:
    return str(path or '').replace('\\', '/')


# --- Placeholders ----------------------------------------------------------------------------------------------------
# The placeholders whose value comes from an option; a run that needs one without a value says which option to pass.
MACHINE = {'ueEngineRoot': '--unreal-engine-root', 'ueProject': '--unreal-project', 'ueProjectName': '--unreal-project',
           'ueFiveEightRoot': '--unreal58-engine-root', 'ueFiveEightProject': '--unreal58-project', 'ueFiveEightProjectName': '--unreal58-project',
           'godotExe': '--godot-exe', 'godotBuildDir': '--godot-build-dir', 'unityExe': '--unity-exe', 'unityProject': '--unity-project',
           'unitySevenExe': '--unity7-exe', 'unitySevenProject': '--unity7-project'}


class MissingOption(Exception):
    """A step needs a value nobody gave."""


class Placeholders:
    """Fills {name} in the steps of test-impact.json. {name...} as a whole argument becomes one argument per value."""

    def __init__(self, values: dict[str, str | list[str]], show_missing: bool = False):
        self.values, self.show_missing = values, show_missing

    def text(self, text: str, suite: str) -> str:
        def fill(match: re.Match) -> str:
            name = match[1]
            if (own := f'{name}@{suite}') in self.values:   # a suite that runs every test beside one that does not
                return self.values[own]
            if name == 'data':
                return f"{self.values['work']}/data/{suite}"
            if name in self.values and not self.values[name] and not self.show_missing:
                raise MissingOption(f'{name} (pass {MACHINE.get(name, name)})')
            return str(self.values.get(name, match[0]) or f'<{name}>')
        return re.sub(r'\{([A-Za-z]+)\}', fill, text)

    def arguments(self, texts: list[str], suite: str) -> list[str]:
        found = []
        for text in texts:
            several = re.fullmatch(r'\{([A-Za-z]+)\.\.\.\}', text)
            found += self.values[several[1]] if several else [self.text(text, suite)]
        return found

    def show(self, step: dict, suite: str) -> str:
        """The step as a command to read."""
        if 'manual' in step:
            return 'manual: ' + self.text(step['manual'], suite)
        variables = [f'{name}={self.text(value, suite)}' for name, value in step.get('env', {}).items()]
        return ' '.join([*variables, *(f'"{word}"' if re.search(r'\s', word) else word for word in self.arguments(step['run'], suite))])


def scope_values(selection: Selection) -> dict[str, str | list[str]]:
    """The feature-scoped arguments: the chosen tests of each kind, or what runs them all."""
    scope = selection.scope

    def ctest_regex(names: list[str]) -> str:
        return '^(' + '|'.join(re.sub(r'([\\.^$|()\[\]{}*+?])', r'\\\1', name) for name in names) + ')$' if names else '.'
    return {'dotnetSwitches': scope.get('dotnet', ['--all']), 'ctestRegex': ctest_regex(selection.plain_ctests), 'ctestFixtureRegex': ctest_regex(selection.fixture_ctests),
            'ueFilter': '+'.join(scope.get('unreal', [])) or 'StartsWith:Libera', 'godotSmokes': ','.join(scope.get('godot', [])) or 'all',
            'unityMethods': ','.join(scope.get('unity', [])) or 'all',
            **{f'{name}@{suite}': every for suite in selection.whole for name, every in (('ueFilter', 'StartsWith:Libera'), ('unityMethods', 'all'))}}


def folder_key(folder: Path | str, length: int) -> str:
    """Names a folder in a lock or work folder; the same for every way to write the path on Windows, and in older checkouts."""
    return hashlib.sha256(os.path.abspath(folder).rstrip('\\/').lower().encode()).hexdigest()[:length]


def default_work_root(repository: Path, fresh: bool) -> Path:
    """One work folder per checkout, reused run after run, so the test binary, liberafx_native and the fixtures build
    incrementally (a fresh folder costs 100-180 s of setup). The per-folder build lock keeps two runs out of one folder."""
    name = f'select-{time.strftime("%Y%m%d-%H%M%S")}-{os.getpid()}' if fresh else f'select-{folder_key(repository, 12)}'
    return paths.workspace_or_temp(name, f'lfx-{name}')


def run_values(selection: Selection, machine: dict[str, str], work: Path, fixtures: str) -> dict[str, str | list[str]]:
    native = work / 'native'
    library = native / ('Release' if processes.WINDOWS else '') / processes.library_name('liberafx_native')
    folders = {'repo': selection.repository, 'work': work, 'bin': work / 'bin', 'nativeBuild': native, 'native': library,
               'fixtures': fixtures or work / 'fixtures', 'python': sys.executable}
    return {**scope_values(selection), **machine, **{name: slashes(value) for name, value in folders.items()}}


def shown_values(selection: Selection, machine: dict[str, str], fixtures: str) -> dict[str, str | list[str]]:
    """For a listing without a run."""
    return {**scope_values(selection), **machine, 'repo': '.', 'work': '<work>', 'bin': '<work>/bin', 'nativeBuild': '<work>/native',
            'native': '<native-dll>', 'fixtures': slashes(fixtures) or '<work>/fixtures', 'python': 'python'}


# --- The run ---------------------------------------------------------------------------------------------------------
class StepFailed(Exception):
    """A step of a suite failed; the message is the suite's detail."""


class StepSkipped(Exception):
    """A step ended with 77: nothing it needs is on this machine, so it checked nothing."""


@dataclasses.dataclass
class Options:
    """The options of Select-Tests that matter to a run."""
    engines_allowed: bool = False     # --include-engines
    serial: bool = False
    captures: bool = True
    skip_setup: bool = False
    fixtures: str = ''
    child_command: tuple[str, ...] = ()   # this run's own command without what suite_run adds for one parallel suite


def decoded(line: bytes) -> str:
    """Programs write UTF-8 or the machine's own code page."""
    try:
        text = line.decode('utf-8')
    except UnicodeDecodeError:
        text = line.decode(locale.getencoding(), errors='replace')
    return text.rstrip('\r\n')


class SuiteRun:
    def __init__(self, selection: Selection, values: dict[str, str | list[str]], options: Options):
        self.selection, self.options, self.values = selection, options, values
        self.impact, self.suites = selection.impact, selection.impact.suites
        self.work = Path(values['work'])
        self.placeholders = Placeholders(values)
        self.skipped = self._skip_reasons()
        self.results: list[dict] = []
        self.failed_tests: dict[str, list[str]] = {}   # suite -> its failed tests by name, when the runner's files say which
        self.manual: list[str] = []
        self.running: set[int] = set()   # the programs of the steps that run now
        self.done_setup: set[str] = set()
        self.only_alone = False         # a part of the running suite passed only at a second attempt
        self.left_out: list[str] = []   # what the steps of the running suite skipped
        # LIBERAFX_KEEP_ENGINES (the local CI): when an engine fails, the others go on, so that one run finds as many faults as
        # possible. Taken out of the environment: the tests of this script, which a suite runs, are not meant.
        self.keep_engines = bool(os.environ.pop('LIBERAFX_KEEP_ENGINES', ''))
        self.kept = ''                  # which kept fixtures the running suite took instead of making them
        self.kept_keys: dict[str, tuple[dict[str, str], dict[str, str]]] = {}   # suite -> what it reads, and what it stages itself, before it ran
        self.second_attempts: list[str] = []   # the steps of regen-fixtures.py that failed once

    def will_run(self, suite: str) -> bool:
        return suite in self.selection.selected and suite not in self.skipped

    # --- What does not run, and why ----------------------------------------------------------------------------------
    def _skip_reasons(self) -> dict[str, str]:
        selection, scope = self.selection, self.selection.scope
        skipped = {suite: "engine runs need the user's go-ahead: pass --include-engines" for suite in selection.selected
                   if self.suites[suite].get('engine') and not self.options.engines_allowed}
        # A suite whose kind of tests the changed features do not have. Checked before the required suites below, so a skipped
        # consumer does not pull in fixtures.
        kinds = {suite: kind for kind, suite in test_names.KIND_SUITES.items()}
        kinds |= {other: kinds[everyday] for everyday, other in ENGINE_VERSION_SUITES.items() if everyday in kinds} | {'native-fixture-ctest': 'ctest'}
        for suite, kind in kinds.items():
            if suite in selection.selected and not scope.get(kind, True):
                skipped.setdefault(suite, 'the changed features have no tests of this kind')
        if scope.get('ctest'):   # #255: split by the fixture label
            for suite, tests, why in (('native-ctest', selection.plain_ctests, "the changed features' ctests all read fixtures (native-fixture-ctest runs them)"),
                                      ('native-fixture-ctest', selection.fixture_ctests, 'the changed features have no ctest that reads fixtures')):
                if suite in selection.selected and not tests and suite not in selection.whole:
                    skipped.setdefault(suite, why)
        # Suites that are only required by others run when one of their consumers runs.
        for suite in selection.selected:
            if suite in skipped or suite in selection.direct:
                continue
            if all(consumer in skipped or consumer not in selection.selected for consumer in selection.required_by.get(suite, [])):
                skipped[suite] = 'only required by suites that will not run'
            elif suite == 'fixtures-regen' and self.options.fixtures and Path(self.options.fixtures).is_dir():
                skipped[suite] = f'using existing fixtures at {self.options.fixtures}'
        return skipped

    def missing_options(self) -> list[str]:
        """What the run needs and nobody gave, found before any time is spent on the first suite."""
        missing = []
        for suite in filter(self.will_run, self.selection.selected):
            for step in self.all_steps(suite):
                for text in (*step.get('run', []), *step.get('env', {}).values(), *step.get('expect', [])):
                    try:
                        self.placeholders.arguments([text], suite)
                    except MissingOption as error:
                        missing.append(str(error))
        return unique(missing)

    # --- One step ----------------------------------------------------------------------------------------------------
    def step(self, step: dict, suite: str, say: Callable = say) -> None:
        command = self.placeholders.arguments(step['run'], suite)
        variables = {name: self.placeholders.text(value, suite) for name, value in step.get('env', {}).items()}
        if 'LIBERAFX_DATA_ROOT' in variables:
            Path(variables['LIBERAFX_DATA_ROOT']).mkdir(parents=True, exist_ok=True)
        say(f'    > {self.placeholders.show(step, suite)}', 'grey')
        lines = []
        try:
            process = subprocess.Popen(command, cwd=self.selection.repository, env=engine_run.environment(variables),
                                       stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        except OSError as error:
            raise StepFailed(f'[{suite}] {command[0]} did not start: {error}') from error
        self.running.add(process.pid)
        try:
            for line in process.stdout:
                lines.append(decoded(line))
                say(lines[-1])
            code, output = engine_run.signed(process.wait()), '\n'.join(lines)
        except BaseException:   # Ctrl+C, or asked to end
            processes.stop_tree(process.pid)
            raise
        finally:
            self.running.discard(process.pid)
        self.second_attempts += [line for line in lines if line.startswith(fixture_cache.SECOND_ATTEMPT)]
        self.only_alone |= any(' parallel-only (' in line for line in lines)
        self.left_out += [f'{skip.test} {{{skip.condition}}}' for skip in test_skips.find_skips(lines, suite)]
        if code == 77:
            raise StepSkipped
        if code:
            raise StepFailed(f'[{suite}] {command[0]} exited with {code}')
        if (pattern := step.get('failPattern')) and re.search(pattern, output, re.MULTILINE):
            raise StepFailed(f'[{suite}] output matched failure pattern {pattern}')
        if (pattern := step.get('passPattern')) and not re.search(pattern, output, re.MULTILINE):
            raise StepFailed(f'[{suite}] output did not report success ({pattern})')
        for path in (self.placeholders.text(text, suite) for text in step.get('expect', [])):
            if not Path(path).exists():
                raise StepFailed(f'[{suite}] expected output is missing: {path}')

    def setup_of(self, suite: str) -> list[str]:
        """The setup of a suite. "drivers" names a file of engine tests and which of them run: those with a "driver" are started by
        the test program, so only they need it built. Without it, a runner would take whatever was built there last."""
        definition, names = self.suites[suite], []
        if drivers := definition.get('drivers'):
            entries = json.loads((self.selection.repository / drivers['file']).read_text(encoding='utf-8-sig'))[drivers['list']]
            chosen = engine_run.split_names(self.placeholders.text(drivers['tests'], suite))
            wanted = entries if 'all' in chosen else [part for name in chosen for part in unity_groups.split_sequence(name)]
            if any(name not in entries or entries[name].get('driver') for name in wanted):
                names = [drivers['setup']]
        return test_selection.setup_order(self.impact.setup, [*names, *definition.get('setup', [])])

    def all_steps(self, suite: str) -> list[dict]:
        return [step for name in self.setup_of(suite) for step in self.impact.setup[name]['steps']] + self.suites[suite]['steps']

    def remove_foreign_build(self) -> None:
        """CMake refuses a build folder that was made for other sources. It is deleted when this run owns it: it lies in {work}, and it was
        made for this checkout (its Core was moved) or {work} is the checkout's default work folder. Any other one may be a build that
        another worktree still uses (--work-root names its folder), so the run stops."""
        folder = Path(self.values['nativeBuild'])
        cache = folder / 'CMakeCache.txt'
        source = re.search(r'(?m)^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$', cache.read_text(encoding='utf-8', errors='replace')) if cache.is_file() else None
        if source and files.full_path(source[1].strip()) != files.full_path(self.selection.repository / 'Core'):
            made_for, repository = files.full_path(source[1].strip()), files.full_path(self.selection.repository)
            own = files.full_path(self.work) == files.full_path(default_work_root(repository, fresh=False)) or made_for.is_relative_to(repository)
            if not own or not files.full_path(folder).is_relative_to(files.full_path(self.work)):
                raise StepFailed(f'{slashes(folder)} is the native build of other sources ({slashes(made_for)}) and may still be in use, so it is not deleted. '
                                 'Give this checkout a work folder of its own (--work-root), or delete that folder yourself.')
            say(f'    {slashes(folder)} was made for {slashes(made_for)}: it is made again', 'yellow')
            files.remove_tree(folder)

    def setup(self, names: Iterable[str]) -> None:
        for name in names:
            if name not in self.done_setup:
                say(f"  setup: {self.impact.setup[name]['title']}", 'cyan')
                if '{nativeBuild}' in json.dumps(self.impact.setup[name]):
                    self.remove_foreign_build()
                for step in self.impact.setup[name]['steps']:
                    self.step(step, f'setup-{name}')
                self.done_setup.add(name)
                if '{nativeBuild}' in json.dumps(self.impact.setup[name]):
                    self.tell_library()

    def tell_library(self) -> None:
        """Which library this run built, of which commit; the test programs name the one they loaded in the same way (#430)."""
        library = Path(self.values['native'])
        if library.is_file():
            commit = (test_selection.git_lines(self.selection.repository, 'rev-parse', '--short=10', 'HEAD') or ['unknown'])[0]
            say(f'    liberafx_native of commit {commit}: {slashes(library)}, SHA-256 {hashlib.sha256(library.read_bytes()).hexdigest()[:12].upper()}')

    # --- One suite ---------------------------------------------------------------------------------------------------
    def add(self, suite: str, status: str, seconds: float = 0, waits: dict[str, float] | None = None, detail: str = '') -> bool:
        self.results.append({'Suite': suite, 'Status': status, 'Seconds': round(seconds, 1), **(waits or NO_WAITS), 'Detail': detail})
        if not self.selection.request.only_suites:   # a suite of the parallel group is told by the run that started it
            with open(self.work / PROGRESS, 'a', encoding='utf-8') as file:
                file.write(json.dumps({**self.results[-1], 'Failed': self.failed_tests.get(suite, [])}) + '\n')
        return status == 'PASS'

    @contextlib.contextmanager
    def waits(self, suite: str):
        """Engine locks, and engine runs that wait for memory, write how long each wait took to LIBERAFX_LOCK_WAIT_LOG; gives a function
        that adds up each of the two."""
        log = self.work / f'lock-wait-{suite}.jsonl'
        log.unlink(missing_ok=True)
        os.environ['LIBERAFX_LOCK_WAIT_LOG'] = str(log)

        def added_up() -> dict[str, float]:
            waits = dict(NO_WAITS)
            for entry in map(json.loads, log.read_text().splitlines() if log.is_file() else ()):
                waits['MemoryWait' if entry.get('engine') == 'memory' else 'LockWait'] += entry['waitSeconds']
            return {name: round(seconds, 1) for name, seconds in waits.items()}
        try:
            yield added_up
        finally:
            del os.environ['LIBERAFX_LOCK_WAIT_LOG']

    def suite(self, suite: str) -> bool:
        definition, begin, started, self.left_out = self.suites[suite], time.monotonic(), time.time(), []
        self.kept, self.second_attempts, self.only_alone = '', [], False
        say(f"==> [{suite}] {definition['title']}", 'cyan')
        with self.waits(suite) as waited:
            try:
                if definition.get('keep') and not self.options.skip_setup:
                    self.take_or_make(suite)
                else:
                    self.run_steps(suite)
            except StepSkipped:
                say(f'    SKIP: {self.skips_seen()}', 'yellow')
                self.add(suite, 'SKIP', time.monotonic() - begin, waited(), self.skips_seen())
                return True   # the run goes on; a run in which nothing else ran still fails
            except (StepFailed, MissingOption) as error:
                say(f'    FAIL: {error}', 'red')
                if names := test_names.failed_tests(suite, self.work, started):
                    self.failed_tests[suite] = names
                self.forget_kept(suite)
                return self.add(suite, 'FAIL', time.monotonic() - begin, waited(), str(error))
            self.keep_green(suite, time.monotonic() - begin, self.skips_seen())
            return self._passed(suite, time.monotonic() - begin, waited(), detail=self.kept or self.skips_seen())

    def run_steps(self, suite: str) -> None:
        if not self.options.skip_setup:
            self.setup(self.setup_of(suite))
        steps = self.suites[suite]['steps']
        if self.suites[suite].get('sideBySide'):
            return self.steps_side_by_side(steps, suite)
        for step in steps:
            if 'manual' in step:
                self.manual.append(f"[{suite}] {self.placeholders.text(step['manual'], suite)}")
            elif self.will_run(step.get('skipIfSelected', '')):
                say(f"    (skipped: covered by {step['skipIfSelected']})", 'grey')
            else:
                self.step(step, suite)

    def steps_side_by_side(self, steps: list[dict], suite: str) -> None:
        """For a suite marked "sideBySide": its steps only read the checkout and write to folders of their own. All of them run, also after
        a failure. The output of a step comes in one piece when it ends."""
        def one(step: dict) -> tuple[Exception | None, list[tuple[str, str]]]:
            lines, begin, problem = [], time.monotonic(), None
            try:
                self.step(step, suite, lambda text='', colour='': lines.append((text, colour)))
            except (StepFailed, StepSkipped, MissingOption) as error:
                problem = error
            lines.append((f"      {time.monotonic() - begin:.1f}s", 'grey'))
            if isinstance(problem, StepFailed):
                problem = StepFailed(f'{problem} ({self.placeholders.show(step, suite)})')
                lines.append((f'    FAIL: {problem}', 'red'))
            return problem, lines

        problems = []
        with concurrent.futures.ThreadPoolExecutor(STEP_JOBS) as pool:
            try:
                for ended in concurrent.futures.as_completed([pool.submit(one, step) for step in steps]):
                    problem, lines = ended.result()
                    problems += [problem] if problem else []
                    for line in lines:
                        say(*line)
            except BaseException:   # Ctrl+C, or asked to end
                pool.shutdown(wait=False, cancel_futures=True)
                for pid in list(self.running):
                    processes.stop_tree(pid)
                raise
        failed = [problem for problem in problems if not isinstance(problem, StepSkipped)]
        if failed:
            raise StepFailed('; '.join(map(str, failed)))
        if problems:
            raise problems[0]

    # --- Kept fixtures -----------------------------------------------------------------------------------------------
    def fixture_inputs(self, suite: str) -> fixture_cache.Inputs | None:
        """None, with the reason in the log, when an input is not known: then nothing kept is used and nothing is kept."""
        try:
            return fixture_cache.find_inputs(self.selection.repository, [self.placeholders.show(step, suite) for step in self.all_steps(suite)])
        except fixture_cache.Unknown as error:
            say(f'    Fixtures are made and not kept: {error}', 'yellow')
            return None

    def take_or_make(self, suite: str) -> None:
        """A suite marked "keep" only writes {fixtures}: new ones from the same inputs would be the same, so they are kept and copied."""
        if os.environ.get('LIBERAFX_FIXTURE_CACHE') == 'off':
            return self.run_steps(suite)
        cache, output = fixture_cache.Cache(self.work / 'fixture-cache'), Path(self.values['fixtures'])
        inputs = self.fixture_inputs(suite)
        if inputs and cache.restore(inputs, output):
            self.kept = f'kept fixtures {inputs.key[:12]} (no input changed)'
            return say(f'    Took the {self.kept}', 'green')
        if inputs:
            say(f'    No kept fixtures fit, {cache.what_changed(inputs)}', 'grey')
        self.run_steps(suite)
        if self.second_attempts:   # a later run would take them and say nothing about the failure
            return say('    Not kept: a step passed only at the second attempt', 'yellow')
        # A file that changed meanwhile: nobody knows which of the two versions the fixtures are from.
        if inputs and (after := self.fixture_inputs(suite)):
            if after == inputs:
                cache.store(inputs, output)
            else:
                say('    Not kept: an input changed while the fixtures were made', 'yellow')

    # --- Green results that are kept -----------------------------------------------------------------------------------
    def kept_key(self, suite: str) -> tuple[dict[str, str], dict[str, str]]:
        """Everything that a suite marked "kept" reads (docs/design/local-ci.md, "Green results are kept"), and the state of the project that it stages itself."""
        steps, text, values = self.all_steps(suite), json.dumps(self.all_steps(suite)), self.values
        read = {name: values[name] for name in ('fixtures', 'ueProject', 'ueFiveEightProject', 'unityProject', 'unitySevenProject', 'godotExe', 'unityExe', 'unitySevenExe')
                if f'{{{name}}}' in text}
        for name in ('ueProject', 'ueFiveEightProject'):
            if name in read:
                read[name] = Path(read[name]).parent
        for name in ('ueEngineRoot', 'ueFiveEightRoot'):
            if f'{{{name}}}' in text:
                read |= {f'{name}:{file}': Path(values[name], file) for file in ('Engine/Build/Build.version', 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe')}
        if '{godotBuildDir}' in text and os.environ.get('GODOT_CPP_DIR'):
            read['godotCpp'] = os.environ['GODOT_CPP_DIR']
        places = {name: read[name] for name in read if name.endswith('Project')} | {name: values[name] for name in ('work', 'fixtures', 'godotBuildDir') if values.get(name)}
        staged = {name: read.pop(name) for name in [self.suites[suite].get('stages')] if name in read}
        commands = [f"{self.placeholders.show(step, suite)} {step.get('passPattern', '')} {step.get('failPattern', '')}" for step in steps]
        return (kept_results.whole_checkout(self.selection.repository, commands, kept_results.Places(repo=self.selection.repository, **places), read),
                kept_results.contents(staged))

    def take_kept(self, suite: str) -> bool:
        """Whether an earlier green result with the same inputs was taken. Not in a child of a parallel run: its parent has looked. Not for the local CI
        (LIBERAFX_KEEP_ENGINES): it has its own (local_ci/kept.py), and it checks that an engine was built from the commit."""
        if self.suites[suite].get('kept') != 'checkout' or self.options.skip_setup or self.keep_engines or kept_results.mode() == 'off':
            return False
        try:
            parts, staged = self.kept_keys[suite] = self.kept_key(suite)
        except fixture_cache.Unknown as error:
            say(f'    [{suite}] No earlier result is looked for and none is kept: {error}', 'yellow')
            return False
        except MissingOption:
            return False   # the step says it
        if kept_results.mode() == 'fresh':
            return False
        store = kept_results.Store()
        if kept := store.find(suite, parts, staged.get):
            say(f'    [{suite}] Not run, {kept.text()}', 'green')
            return self.add(suite, 'PASS', detail=kept.text())
        say(f'    [{suite}] No earlier result fits, {store.why_not(suite, parts, staged.get)}', 'grey')
        return False

    def keep_green(self, suite: str, seconds: float, skips: str) -> None:
        before = self.kept_keys.pop(suite, None)
        if not before:
            return
        if skips:
            return say(f'    [{suite}] Not kept: it skipped a check', 'yellow')
        if self.only_alone:
            return say(f'    [{suite}] Not kept: a part of it passed only at the second attempt', 'yellow')
        try:
            after, staged = self.kept_key(suite)
        except fixture_cache.Unknown as error:
            return say(f'    [{suite}] Not kept: {error}', 'yellow')
        if changed := sorted(name for name in after.keys() | before[0].keys() if after.get(name) != before[0].get(name)):
            return say(f"    [{suite}] Not kept, changed while it ran: {', '.join(changed[:3])}", 'yellow')
        commit = kept_results.commit_of(self.selection.repository)
        kept_results.Store().keep(suite, after, staged, kept_results.Kept(commit, time.time(), seconds))

    def forget_kept(self, suite: str) -> None:
        if self.kept_keys.pop(suite, None):
            kept_results.Store().forget(suite)

    def skips_seen(self) -> str:
        """The LIBERA-SKIP lines of the suite, for the last table: a pass that left something out says so there too."""
        shown = unique(self.left_out)
        return f"skipped: {', '.join(shown[:3])}{f' and {len(shown) - 3} more' if len(shown) > 3 else ''}" if shown else ''

    def _passed(self, suite: str, seconds: float, waits: dict[str, float], name: str = '', detail: str = '') -> bool:
        waited = ''.join(f', {waits[name]}s waiting for {what}' for name, what in (('LockWait', 'engine locks'), ('MemoryWait', 'memory')) if waits[name])
        say(f'    {name}PASS ({seconds:.1f}s{waited})', 'green')
        return self.add(suite, 'PASS', seconds, waits, detail)

    # --- Suites side by side -----------------------------------------------------------------------------------------
    def parallel_suites(self) -> list[str]:
        """The suites marked "parallel" in test-impact.json (each engine, packaging) run side by side after every other suite: each
        engine has its own lock (engine_lock.py) and they need nothing from each other. Fewer than two: no group, they run in
        tier order."""
        if self.options.serial or self.selection.request.only_suites:
            return []
        group = [suite for suite in self.selection.selected if self.suites[suite].get('parallel') and self.will_run(suite)]
        return group if len(group) > 1 else []

    def run_parallel(self, group: list[str]) -> bool:
        """Each suite of the group runs in a child Select-Tests (--only-suite) after their shared setup is done here once, so
        two children never build the same native folder."""
        for suite in group:
            try:
                self.setup(self.setup_of(suite))
            except (StepFailed, MissingOption) as error:
                say(f'    FAIL: {error}', 'red')
                return self.add(suite, 'FAIL', detail=str(error))
        logs = self.work / 'logs'
        logs.mkdir(parents=True, exist_ok=True)
        children = [Child(self, suite, logs) for suite in group]
        pending, passed = list(children), True
        # Children end in any order. Once one has failed the run stops, so children still waiting for an engine lock (or not yet
        # at their engine work) are stopped instead of queueing for hours (#238); one already holding its lock finishes.
        while pending:
            ended = [child for child in pending if child.ended()]
            for child in ended:
                pending.remove(child)
                passed = self._child_result(child) and passed
                if child.process.returncode and not child.cancelled and pending and not self.keep_engines:
                    stopped = engine_lock.stop_waiters([other.process.pid for other in pending])
                    for other in [other for other in pending if other.process.pid in stopped]:
                        other.cancelled = f'cancelled: [{child.suite}] failed while it waited for its engine lock'
                        say(f'    [{other.suite}] cancelled (still waiting for its engine lock after [{child.suite}] failed)', 'yellow')
            if not ended:
                time.sleep(0.5)
        return passed

    def _child_result(self, child: 'Child') -> bool:
        suite, code = child.suite, engine_run.signed(child.process.returncode)
        if child.cancelled:
            return self.add(suite, 'FAIL', detail=child.cancelled)
        report = json.loads(child.timing.read_text(encoding='utf-8')) if child.timing.is_file() else {'suites': [], 'failedTests': {}}
        entry = next((row for row in report['suites'] if row['Suite'] == suite), {})
        if suite in report['failedTests']:
            self.failed_tests[suite] = report['failedTests'][suite]
        seconds, waits = child.end - child.begin, {name: entry.get(name, 0) for name in NO_WAITS}
        if code == 0 and entry.get('Status') == 'PASS':
            self.keep_green(suite, seconds, entry.get('Detail', ''))
            return self._passed(suite, seconds, waits, f'[{suite}] ', entry.get('Detail', ''))
        detail = entry.get('Detail') or f'exit {code}; see {child.log}'
        self.forget_kept(suite)
        say(f'    [{suite}] FAIL: {detail}', 'red')
        for line in child.log.read_bytes().splitlines()[-30:]:
            say(f'      {decoded(line)}')
        return self.add(suite, 'FAIL', seconds, waits, detail)

    # --- The whole run -----------------------------------------------------------------------------------------------
    @contextlib.contextmanager
    def build_locks(self):
        """One run at a time per checkout and per work folder. The .NET builds share the checkout's obj folders and its
        Core/build-native (LiberaFx.csproj builds liberafx_native there when nobody names a finished one), and the setup builds <work>/native:
        two CMake builds of one build folder at once fail with "Cannot restore timestamp ... generate.stamp: access denied"
        and leave targets unbuilt. Runs in different worktrees still run side by side."""
        locks = engine_lock.EngineLocks()
        with contextlib.ExitStack() as held:
            for folder in (self.selection.repository, self.work):
                held.enter_context(locks.held(f'build-{folder_key(folder, 16)}', f'Select-Tests --run builds ({self.selection.repository}, {slashes(self.work)})'))
            yield

    def open_captures(self) -> Path | None:
        """#279: a full engine run saves the images the engine tests read back as PNG under <work>/captures/<engine>/<test>/
        (emptied first); the runners pass the folder on to the engines. --no-captures, and every run without --include-engines,
        saves nothing. The children of a parallel run inherit the variable."""
        if not (self.options.engines_allowed and self.options.captures) or self.selection.request.only_suites or not any(
                self.suites[suite].get('engine') and self.will_run(suite) for suite in self.selection.selected):
            return None
        root = self.work / 'captures'
        if (root / 'diff.json').is_file():   # the last full run's comparison numbers stay, for the change since then
            shutil.copyfile(root / 'diff.json', self.previous_diff)
        engine_run.new_folder(root)
        os.environ['LIBERAFX_TEST_CAPTURES'] = str(root)
        return root

    @property
    def previous_diff(self) -> Path:
        return self.work / 'captures-previous-diff.json'

    def run(self) -> int:
        crash_dialogs.disable_crash_dialogs()   # every child inherits it: a crash fails its test at once
        os.environ.setdefault('PYTHONIOENCODING', 'utf-8')
        self.work.mkdir(parents=True, exist_ok=True)
        with self.build_locks():
            if not self.selection.request.only_suites:
                (self.work / PROGRESS).unlink(missing_ok=True)
            captures = self.open_captures()
            # #280: engine runs accept no skip that Tools/test-skip-allowlist.json does not name; the runners fail on one.
            if self.options.engines_allowed:
                os.environ['LIBERAFX_REQUIRE_NO_SKIPS'] = '1'
            started, begin = datetime.datetime.now().astimezone(), time.monotonic()
            passed = self._run_suites()
            seconds = round(time.monotonic() - begin, 1)
        timing = self.write_timing(started, seconds)
        say(f'\n=== Selected test summary ({seconds}s wall; timing: {timing}) ===')
        engine_run.print_table(self.results)
        if captures:
            self.show_captures(captures)
        if self.manual:
            say('Manual follow-up (not run by this script):', 'yellow')
            for line in self.manual:
                say(f'  {line}', 'yellow')
        if not passed:
            say('Stopped at the first failure.', 'red')
            return 1
        # #305: a run whose every suite was skipped tested nothing. A suite named with --only-suite must run.
        ran = [row['Suite'] for row in self.results if row['Status'] == 'PASS']
        not_run = [suite for suite in self.selection.request.only_suites if suite not in ran]
        if not_run or not ran:
            say(f"FAIL: {', '.join(not_run) + ' did not run' if not_run else 'nothing ran: every selected suite was skipped'} (the table above says why).", 'red')
            return 1
        return 0

    def _run_suites(self) -> bool:
        group = self.parallel_suites()
        if group:
            say(f"Running side by side at the end: {', '.join(group)}")
        for tier in self.impact.tiers:
            for suite in [suite for suite in self.selection.selected if self.suites[suite]['tier'] == tier['id']]:
                if suite in self.skipped:
                    say(f'==> [{suite}] SKIP: {self.skipped[suite]}', 'yellow')
                    self.add(suite, 'SKIP', detail=self.skipped[suite])
                elif suite not in group and not self.take_kept(suite) and not self.suite(suite):
                    return False
        # Only now: the fixtures are made, and they are in the key.
        group = [suite for suite in group if not self.take_kept(suite)]
        return not group or self.run_parallel(group)

    def write_timing(self, started: datetime.datetime, seconds: float) -> Path:
        only = self.selection.request.only_suites
        timing = self.timing_file('+'.join(only))
        head = test_selection.git_paths(self.selection.repository, 'rev-parse', 'HEAD') or ['']
        engine_run.write_json(timing, {'started': started.isoformat(), 'wallSeconds': seconds, 'base': self.selection.request.base,
                                       'commit': head[0], 'suites': self.results, 'failedTests': self.failed_tests})
        return timing

    def timing_file(self, suites: str) -> Path:
        return self.work / (f'test-timing-{suites}.json' if suites else 'test-timing.json')

    def show_captures(self, root: Path) -> None:
        say(f'Captures (read-back images of the engine tests; FAIL_ = a failed test): {root}')
        rows = test_captures.capture_summary(root)
        if rows:
            engine_run.print_table(rows)
        else:
            say('  (none saved)')
        # The three engines' images of one scene, pair by pair (Tools/engine-capture-pairs.json). Report only: a failure here
        # never changes the run's result.
        if sum(1 for row in rows if row['Images']) >= 2:
            subprocess.run([sys.executable, str(paths.REPOSITORY / 'Tools/Compare-EngineCaptures.py'), str(root), '--previous', str(self.previous_diff)])


class Child:
    """One suite of the parallel group: a Select-Tests of its own with a log file."""

    def __init__(self, run: SuiteRun, suite: str, logs: Path):
        self.suite, self.log, self.timing, self.cancelled = suite, logs / f'{suite}.log', run.timing_file(suite), ''
        self.timing.unlink(missing_ok=True)   # a child that dies before it writes its results must not leave the last run's behind
        command = [*run.options.child_command, '--run', '--include-engines', '--skip-setup', '--only-suite', suite,
                   '--engines', run.suites[suite].get('engine', 'None'), '--fixtures', run.values['fixtures'], '--work-root', run.values['work']]
        say(f"==> [{suite}] {run.suites[suite]['title']} (in parallel; log {self.log})", 'cyan')
        with open(self.log, 'wb') as out, open(logs / f'{suite}.err.log', 'wb') as err:
            self.process = subprocess.Popen(command, cwd=run.selection.repository, stdin=subprocess.DEVNULL, stdout=out, stderr=err)
        self.begin, self.end = time.monotonic(), 0.0

    def ended(self) -> bool:
        if self.process.poll() is None:
            return False
        self.end = self.end or time.monotonic()
        return True
