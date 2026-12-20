"""Runs the Unity verifications listed in Runtime/Integrations/Unity/Editor/Tests/verifications.json, one Unity batch process
each (a project can be open in only one Unity at a time), with each one's fixture variables. Stage the project first with
stage-unity.py.

  python run-unity-verifications.py --unity-exe <Unity> --unity-project <staged project> --fixtures <regen-fixtures output>
      --output <work folder> [--methods a,b | all] [--test-bin <CommentImageSmokeTests folder>] [--workers N]
      [--no-warmup | --warmup-timeout-seconds 7200]

Entries marked freshProject run in a fresh copy of the staged project; projectFiles are copied in first. An entry with
after = <method> runs right after that one, in the same project (the runner adds that one when it is not selected). An entry
with driver = <switch> runs CommentImageSmokeTests <switch> (from --test-bin, else built into <output>/bin), which starts
Unity itself; LIBERAFX_UNITY_EDITOR names the Unity executable for it. Exit code 0 when every run passed.
Before the verifications, LiberaFx.Unity.Editor.LiberaShaderWarmup.Run compiles every package compute kernel and shader pass
in the project (and does a new Library's first import) under its own time limit (0 = none), then exits cleanly so the Editor
caches the variants: the per-entry limits then time the verification, not FXC. It is the "(shader warm-up)" row of the
results. Many verifications write their numbers, and why they failed, only to a text file in the project root that the next run
overwrites. Each run's files are kept as <output>/logs/<Class.Method>.<file>.txt, and a failure prints their text.
A verification that still times out while the shader compiler is busy is reported as "timeout while compiling
shaders" (the warm-up misses a variant: extend it).
--workers N (default 1, or LIBERAFX_UNITY_WORKERS) splits the selected entries into N shards that run at the same time, each
in its own copy of the staged project: an entry stays with the one it runs "after", and every driver entry goes to one shard."""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import crash_dialogs, engine_lock, engine_run, files, paths, processes, test_captures, test_skips, unity_project, unity_template
from liberatools.engine_run import Exit, Result, RunError

MANIFEST = 'Runtime/Integrations/Unity/Editor/Tests/verifications.json'
PROJECT_FOLDERS = ('Assets', 'Packages', 'ProjectSettings')
SHARD = 'LIBERAFX_UNITY_SHARD'
WARMUP = '(shader warm-up)'


def choose(text: str, entries: dict[str, dict]) -> list[str]:
    """The chosen methods; one with "after" is a second step in the project of the entry it names, which runs right before it."""
    ordered: list[str] = []
    for method in engine_run.choose(text, entries, 'verifications.json'):
        first = entries[method].get('after')
        if first and first not in entries:
            raise RunError(f'{method} runs after {first}, which is not in verifications.json')
        ordered += [name for name in (first, method) if name and name not in ordered]
    return ordered


def compiling_shaders(pid: int, log: Path) -> bool:
    """Asked at a time limit: is the run compiling shaders? Yes when a UnityShaderCompiler under it uses the processor over
    two seconds, or the log ends with shader compiler output."""
    names = processes.names()
    compilers = [child for child in processes.tree(pid) if names.get(child, '').startswith('UnityShaderCompiler')]
    if compilers:
        before = sum(map(processes.cpu_seconds, compilers))
        time.sleep(2)
        if sum(map(processes.cpu_seconds, compilers)) - before > 0.2:
            return True
    last = [line for line in test_skips.read_log(log)[-15:] if line.strip()][-1:] if log.is_file() else []
    return bool(last and re.search(r'^Shader (warning|error) in |Compiling shader|Compiled shader|shader compiler', last[0], re.IGNORECASE))


def text_files(*folders: Path) -> dict[Path, tuple[int, int]]:
    """The *.txt directly in the folders, with what tells that one was written again."""
    return {file: (file.stat().st_mtime_ns, file.stat().st_size) for folder in folders for file in folder.glob('*.txt') if file.is_file()}


class Timings:
    """Seconds of earlier runs on this machine; they balance the shards. In LIBERAFX_TEST_TIMINGS, else in the test workspace."""

    def __init__(self):
        given = os.environ.get('LIBERAFX_TEST_TIMINGS')
        self.file = (Path(given) if given else paths.workspace_or_temp('.timings', 'liberafx-timings')) / 'unity-verifications.json'
        try:
            self.seconds = {name: float(value) for name, value in unity_project.read_json(self.file).items()}
        except (OSError, ValueError):
            self.seconds = {}

    def weight(self, methods: list[str]) -> float:
        return sum(self.seconds.get(method, 10) for method in methods)

    def record(self, results: list[Result]) -> None:
        self.seconds |= {result.test: float(result.seconds) for result in results
                         if result.result == 'PASS' and result.seconds and not result.test.startswith('(')}
        try:
            self.file.parent.mkdir(parents=True, exist_ok=True)
            unity_project.write_json(self.file, dict(sorted(self.seconds.items())))
        except OSError:
            pass


class Runner:
    def __init__(self, options: argparse.Namespace):
        self.options, self.repo, self.output, self.project = options, options.repo, options.output, options.unity_project
        self.entries: dict[str, dict] = json.loads((self.repo / MANIFEST).read_text(encoding='utf-8'))['verifications']
        self.wanted = choose(options.methods, self.entries)
        self.logs, self.artifacts = self.output / 'logs', self.output / 'artifacts'
        for folder in (self.logs, self.artifacts):
            folder.mkdir(parents=True, exist_ok=True)
        version = re.match(r'\d+', unity_project.project_version(self.project) or unity_project.editor_version(options.unity_exe))
        self.major = int(version[0]) if version else 0
        self.timings = Timings()
        self.results: list[Result] = []
        self.projects: dict[str, Path] = {}   # the project each method ran in, for those that run after it
        self.test_program: Path | None = None

    # --- Unity -------------------------------------------------------------------------------------------------------
    def run_unity(self, project: Path, log: Path, method: str, seconds: int, draws: bool, leave: bool, variables: dict) -> Exit:
        command = [str(self.options.unity_exe), *unity_project.batch_arguments(project, method, self.major, draws), '-logFile', str(log)]
        if leave:   # the method returns without exiting on success; the others exit the Editor themselves
            command.append('-quit')
        process = engine_run.start(command, env=engine_run.environment(unity_project.shader_compiler_time(), variables),
                                   **processes.hidden_window())
        return self.wait(process, log, seconds)

    def run_driver(self, switch: str, folder: Path, log: Path, seconds: int, variables: dict) -> Exit:
        """The driver writes Unity's own log into its folders."""
        if not self.test_program:
            self.test_program = engine_run.test_binary(self.options.test_bin or self.output / 'bin', self.repo, self.logs / '_test-binary-build.log')
        variables = {**unity_project.shader_compiler_time(), **variables, 'LIBERAFX_UNITY_EDITOR': str(self.options.unity_exe)}
        with open(log, 'wb') as out, open(f'{log}.err', 'wb') as err:
            process = engine_run.start([str(self.test_program), switch], stdout=out, stderr=err, cwd=folder,
                                       env=engine_run.environment(variables), **processes.hidden_window())
            return self.wait(process, log, seconds)

    @staticmethod
    def wait(process: subprocess.Popen, log: Path, seconds: int) -> Exit:
        return engine_run.wait(process, seconds, at_timeout=lambda: 'shaders' if compiling_shaders(process.pid, log) else '')

    def add(self, result: Result, name: str) -> None:
        self.results.append(result)
        print(f'{result.result} {name} {result.seconds}s {result.detail}')

    # --- The shader warm-up ------------------------------------------------------------------------------------------
    def warm_up(self) -> None:
        """A new Library imports the project and compiles each kernel and pass the first time it is used (minutes for the
        Fluid kernels), which would otherwise land in the first verification's time limit, and a run killed at its limit loses
        the kernel it was compiling. One run with its own limit compiles them all and exits cleanly. Entries with
        freshProject copy the warmed Library. Not needed when only driver entries are selected."""
        if self.options.no_warmup or all(self.entries[method].get('driver') or self.entries[method].get('skip') for method in self.wanted):
            return
        log, seconds, begin = self.logs / '_shader-warmup.log', self.options.warmup_timeout_seconds, time.monotonic()

        def run() -> Exit:
            return self.run_unity(self.project, log, unity_template.WARMUP_METHOD, seconds, True, False, {})
        ended = run()
        # A project seeded from a warmed template (#238) whose import logged a broken-Library error: mark the template broken
        # (the next staging rebuilds it), drop this Library and warm up from scratch.
        errors = unity_template.import_errors(log)
        template = unity_template.mark_broken(self.project, errors) if errors else ''
        if template:
            print(f'Template {template} gave import errors ({errors[0]}); marked broken, warming up with a new Library')
            shutil.copy2(log, self.logs / '_shader-warmup-template-broken.log')
            files.remove_tree(self.project / 'Library')
            ended = run()
        done = re.findall('LIBERA-WARMUP done: (.*)', '\n'.join(test_skips.read_log(log))) if log.is_file() else []
        detail = {'': done[-1] if ended.passed and done else '' if ended.passed else f'{ended.text()}; {log}',
                  'shaders': f'timeout while compiling shaders after {seconds}s; {log}', 'timeout': f'timeout after {seconds}s; {log}'}[ended.why]
        self.add(Result(WARMUP, 'PASS' if ended.passed else 'FAIL', round(time.monotonic() - begin), detail), WARMUP)

    # --- One verification --------------------------------------------------------------------------------------------
    def expand(self, text: str, artifacts: Path, project: Path) -> str:
        def from_json(match: re.Match) -> str:
            """{json:<fixture file>:<dotted path>}: a value of a JSON fixture; numeric segments index arrays."""
            node = json.loads((self.options.fixtures / match[1]).read_text(encoding='utf-8-sig'))
            for segment in match[2].split('.'):
                node = node[int(segment)] if isinstance(node, list) else node[segment]
            return str(node)
        text = re.sub(r'\{json:([^:}]+):([^}]+)\}', from_json, text)
        for placeholder, value in {'{fixtures}': self.options.fixtures, '{artifacts}': artifacts, '{repo}': self.repo, '{project}': project}.items():
            text = text.replace(placeholder, str(value))
        return text

    def project_for(self, method: str, short: str) -> Path:
        entry = self.entries[method]
        if entry.get('after'):
            return self.projects[entry['after']]
        if not entry.get('freshProject'):
            return self.project
        # These refuse to run twice in one project (fixed Assets folders or result files). Only the project itself: result
        # files and captures at the project root must not come along.
        project = engine_run.new_folder(self.output / 'projects' / short)
        for folder in (*PROJECT_FOLDERS, 'Library'):
            if (self.project / folder).is_dir():
                files.copy_tree(self.project / folder, project / folder)
        return project

    def verify(self, method: str) -> None:
        entry, short = self.entries[method], '.'.join(method.split('.')[-2:])
        if entry.get('skip'):
            self.results.append(Result(method, 'SKIP', detail=entry['skip'], condition='manifest'))
            return
        artifacts = engine_run.new_folder(self.artifacts / short)   # some entries refuse folders a previous run left
        first = entry.get('after')
        if first and not any(result.test == first and result.result == 'PASS' for result in self.results):
            self.add(Result(method, 'FAIL', detail=f'needs {first} to pass first'), short)
            return
        project = self.projects[method] = self.project_for(method, short)
        missing = engine_run.copy_listed(entry.get('projectFiles', []), self.options.fixtures, project)
        if missing:
            self.add(Result(method, 'FAIL', detail=f"fixture missing: {', '.join(missing)}"), short)
            return
        log, seconds = self.logs / f'{short}.log', entry.get('timeoutSeconds') or 600
        # #279: the verification's images go to <captures>/unity/<Class.Method>; timed verifications never capture.
        captures = None if entry.get('timed') else test_captures.open_capture(self.options.capture_name, short)
        variables = {name: self.expand(value, artifacts, project) for name, value in entry.get('env', {}).items()}
        variables |= engine_run.capture_variable(captures)
        for old in self.logs.glob(f'{short}.*.txt'):
            files.remove_file(old)
        before, begin = text_files(project, artifacts), time.monotonic()
        if entry.get('driver'):
            ended = self.run_driver(entry['driver'], artifacts, log, seconds, variables)
        else:
            ended = self.run_unity(project, log, method, seconds, bool(entry.get('draws')), bool(entry.get('quit')), variables)
        result = Result(method, 'PASS' if ended.passed else 'FAIL', round(time.monotonic() - begin))
        test_captures.complete_capture(captures, not ended.passed)
        if not ended.passed:
            result.detail = {'': f'{ended.text()}; {log}', 'timeout': f'timeout after {seconds}s; {log}',
                             'shaders': f'timeout while compiling shaders after {seconds}s (the warm-up missed a variant); {log}'}[ended.why]
        elif skip := engine_run.first_skip(log, method):
            result.result, result.condition, result.detail = 'SKIP', skip.condition, f'{{{skip.condition}}} {skip.reason}'
        self.add(result, short)
        reports = self.keep_reports(short, [file for file, state in text_files(project, artifacts).items() if before.get(file) != state])
        if not ended.passed:
            self.explain(method, log, reports)

    def keep_reports(self, short: str, written: list[Path]) -> list[Path]:
        kept = []
        for file in written:
            copy = self.logs / f'{short}.{file.name}'
            try:
                shutil.copyfile(file, copy)
                kept.append(copy)
            except OSError as error:
                print(f'     {file} not kept: {error}')
        return kept

    @staticmethod
    def explain(method: str, log: Path, reports: list[Path]) -> None:
        """The telling lines start with the method: the local CI's excerpt of a failed test takes the lines that name it."""
        telling = re.compile('Exception|error CS|FAIL|failed', re.IGNORECASE)
        lines = [line for line in test_skips.read_log(log) if telling.search(line)][-8:] if log.is_file() else []
        engine_run.print_tail([f'{method}: {line}' for line in lines])
        for report in reports:
            lines = [line for line in test_skips.read_log(report) if line.strip()]
            engine_run.print_tail([f'{report}:', *(f'{method}: {line}' if telling.search(line) else line for line in lines[:60])])
            if len(lines) > 60:
                engine_run.print_tail([f'... {len(lines) - 60} more lines'])

    # --- Shards: several Unity processes at once, each in its own project copy ---------------------------------------
    def shards(self) -> list[list[str]]:
        groups: list[list[str]] = []
        drivers = [method for method in self.wanted if self.entries[method].get('driver')]
        for method in self.wanted:
            if method in drivers:
                continue
            owner = next((group for group in groups if self.entries[method].get('after') in group), None)
            if owner:
                owner.append(method)
            else:
                groups.append([method])
        if drivers:
            groups.append(drivers)
        # Heavier groups first, each to the lightest shard so far.
        shards: list[list[str]] = [[] for _ in range(min(self.options.workers, len(groups)))]
        for group in sorted(groups, key=self.timings.weight, reverse=True):
            min(shards, key=self.timings.weight).extend(group)
        return shards

    def shard_project(self, number: int) -> Path:
        """The copy is kept between runs (the work folder is reused): its Library holds the shaders and imports it compiled
        last time, and a cold Library compiles the Fluid kernels for minutes. Assets, Packages and ProjectSettings mirror the
        staged project; the Library is seeded from it only for a new copy, because copying it over a warm one would replace
        the copy's artifact database with another project's."""
        if number == 0:
            return self.project
        project = self.output / f'worker-{number}-project'
        for folder in PROJECT_FOLDERS:
            if (self.project / folder).is_dir():
                files.sync_tree(self.project / folder, project / folder, purge=True)
        if not (project / 'Library').exists() and (self.project / 'Library').is_dir():
            files.copy_tree(self.project / 'Library', project / 'Library')
        return project

    def run_shards(self, shards: list[list[str]]) -> None:
        options, children = self.options, []
        for number, methods in enumerate(shards):
            project, output = self.shard_project(number), self.output / f'worker-{number}'
            (output / 'results.json').unlink(missing_ok=True)
            command = [sys.executable, str(Path(__file__).resolve()), '--unity-exe', str(options.unity_exe), '--unity-project', str(project),
                       '--fixtures', str(options.fixtures), '--output', str(output), '--methods', ','.join(methods), '--workers', '1',
                       '--repo', str(self.repo), '--capture-name', options.capture_name,
                       '--warmup-timeout-seconds', str(options.warmup_timeout_seconds)]   # each warms the shaders of its own copy
            command += ['--test-bin', str(options.test_bin)] if options.test_bin else []
            command += ['--no-warmup'] if options.no_warmup else []
            log = self.output / f'worker-{number}.log'
            print(f'Shard {number}: {len(methods)} verifications in {project} (log {log})')
            with open(log, 'wb') as out:
                children.append((subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                                                  env=engine_run.environment({SHARD: str(number), 'PYTHONIOENCODING': 'utf-8'})), log, output))
        for number, (child, log, output) in enumerate(children):
            child.wait()
            file = output / 'results.json'
            if file.is_file():
                self.results += [Result(row['Method'], row['Result'], row['Seconds'], row['Detail'], row['Condition'])
                                 for row in json.loads(file.read_text(encoding='utf-8'))]
            else:
                self.results.append(Result(f'shard {number}', 'FAIL', detail=f'no results; see {log}'))
            for line in test_skips.read_log(log):
                if re.match(r'(PASS|FAIL|SKIP) |\s{5}', line):
                    print(line)

    # --- The run -----------------------------------------------------------------------------------------------------
    def run(self) -> int:
        shards = self.shards()
        if len(shards) > 1:
            self.run_shards(shards)
        else:
            self.warm_up()
            for method in self.wanted:
                self.verify(method)
        engine_run.refuse_skips('unity', self.results)
        rows = [{'Method': result.test, 'Result': result.result, 'Seconds': result.seconds, 'Detail': result.detail, 'Condition': result.condition}
                for result in self.results]
        code = engine_run.finish('Unity verifications', rows, self.output)
        if SHARD not in os.environ:   # the parent of the shards records them all
            self.timings.record(self.results)
        return code


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ('--unity-exe', '--unity-project', '--fixtures', '--output'):
        parser.add_argument(name, type=files.full_path, required=True)
    parser.add_argument('--methods', default='all')
    parser.add_argument('--test-bin', type=files.full_path)
    parser.add_argument('--workers', type=int, choices=range(1, 9), default=int(os.environ.get('LIBERAFX_UNITY_WORKERS') or 1))
    parser.add_argument('--warmup-timeout-seconds', type=int, default=7200)
    parser.add_argument('--no-warmup', action='store_true')
    # #279: the folder under LIBERAFX_TEST_CAPTURES (set by Select-Tests for full engine runs) for this engine version.
    parser.add_argument('--capture-name', default='unity')
    parser.add_argument('--repo', type=files.full_path, default=paths.REPOSITORY)
    options = parser.parse_args()
    engine_run.open_output()
    crash_dialogs.disable_crash_dialogs()   # a crashed engine exits at once instead of waiting on the Windows crash dialog
    try:
        with engine_lock.EngineLocks().held('unity', 'Unity verification run'):   # one slot of 2 (#269)
            return Runner(options).run()
    except (RunError, engine_lock.LockTimeout) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
