"""Stages a fresh Godot project with the GDExtension and runs the Godot smokes listed in
Plugins/Godot/Tests/smokes.json, each with its own fixtures, renderers and environment.

  python run-godot-smokes.py --godot-exe <console exe> --build-dir <godot build dir> --fixtures <regen-fixtures output>
      --output <work folder> [--smokes a,b | all] [--renderers mobile,forward_plus] [--test-bin <folder>] [--rendering-driver d3d12]
      [--timings]

Runs use the test project's rendering driver (Vulkan on Windows). A smoke with "d3d12": [renderers] runs again with
Direct3D 12 for those, and reports SKIP {gpu:d3d12} where Godot cannot use it (#304). --rendering-driver d3d12 instead
runs every windowed Forward+ / Mobile smoke with Direct3D 12 only.
Smokes marked testHooks need the GDExtension built with LIBERAFX_GODOT_TEST_HOOKS.
Smokes with a "driver" are started by the editor test binary (CommentImageSmokeTests <driver args>), which plays the
editor's side (execution debugger, PreviewHost) and launches Godot itself. --test-bin names the folder with that binary;
when it is missing there, it is built there (default <work>/testbin) before the engine lock is taken.
Smokes marked "timings" play a few frames of every case in a normal run, for their checks. --timings runs them (or those of
--smokes) with their full timings, in ms per frame, under the measuring lock.
Exit code 0 when every run passed. Use the console Godot executable: its stdout is the log (--log-file is unreliable).
Smokes marked "window" open a real window; do not use the machine meanwhile.
Godot runs with --fixed-fps 60 (each frame is a 1/60 s step, as Unity's captureFramerate = 60, so frame-time-dependent
results do not change under load) and without vsync (Tests/project.godot); "realTime": true in a smoke's entry opts it out. Smokes wait in frames, not wall-clock
time, for simulation. Driver smokes always run in real time (the editor and its pipes need it) and never get --fixed-fps."""
import argparse
import datetime
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import crash_dialogs, engine_lock, engine_run, engine_tests, files, memory_watch, paths, processes, quiet, test_captures, test_skips
from liberatools.engine_run import Exit, Result, RunError

GODOT = Path('Plugins/Godot')
SILENCE = 30.0   # seconds without output after a FAIL line, then the smoke is ended
EXTENSION = 'liberafx_godot.dll' if processes.WINDOWS else 'libliberafx_godot.dylib' if processes.MAC else 'libliberafx_godot.so'


def warn_when_old(extension: Path, repo: Path, build: Path) -> None:
    """A GDExtension older than the last committed runtime or Godot glue change tests old code."""
    last = subprocess.run(['git', '-C', str(repo), 'log', '-1', '--format=%ct', '--', 'Core/Source', 'Core/include', str(GODOT / 'src')],
                          capture_output=True, text=True).stdout.strip()
    built = extension.stat().st_mtime
    if last and built < int(last):
        print(f'WARNING: {extension.name} ({datetime.datetime.fromtimestamp(built):%F %T}) is older than the last runtime/Godot commit '
              f'({datetime.datetime.fromtimestamp(int(last)):%F %T}): rebuild {build}, or check that it builds this checkout.')


def said_fail(*files: Path) -> bool:
    return any(re.search(rb'^(ERROR: )?FAIL\b', file.read_bytes(), re.MULTILINE) for file in files)


def script_error(errors: Path) -> bool:
    """Godot goes on after a GDScript error, but the function that had it ends there, with the checks that it still had."""
    return b'SCRIPT ERROR' in errors.read_bytes()


def child_crash(log: Path) -> str:
    """How another Godot that the smoke started (Tests/liberafx_test_child.gd) crashed, or ''; not the known crash of #243."""
    codes = re.findall(rb'^ENDED child: exit (-?\d+) \(\w+\)(?! \(known)', log.read_bytes(), re.MULTILINE)
    return next((f'; a child {note}' for code in codes if (note := crash_dialogs.crash_note(int(code)))), '')


def first_errors(errors: Path) -> list[str]:
    return [line for line in test_skips.read_log(errors) if re.match(r'(SCRIPT |USER )?ERROR: ', line)][:8]


def engine_errors(errors: Path, expected: list[dict]) -> list[str]:
    """Errors that Godot's own code reports (#616), each once, without those smokes.json names for the smoke. push_error, which
    our scripts, the extension and the checks use, comes from variant_utility.cpp and is left to the smoke."""
    found: dict[str, None] = {}
    head = ''
    for line in test_skips.read_log(errors):
        if re.match(r'(SCRIPT |USER )?ERROR: |(USER )?WARNING: ', line):
            head = line if line.startswith('ERROR: ') else ''
        elif head and (place := re.match(r'\s+at: .*\(([\w./\\]+\.(?:cpp|h|mm|inc)):\d+\)', line)):
            if not place[1].endswith('variant_utility.cpp') and not any(entry['text'] in head for entry in expected):
                found[f'{head} ({place[1]})'] = None
            head = ''
    return list(found)


class Watch:
    """Says when a smoke that has failed already need not go on. The result is FAIL either way, so only the time limit is saved."""

    def __init__(self, log: Path, errors: Path):
        self.files, self.errors = (log, errors), errors
        self.sizes, self.since = (0, 0), time.monotonic()

    def __call__(self) -> str:
        if script_error(self.errors):
            return 'script error'
        sizes = tuple(file.stat().st_size for file in self.files)
        if sizes != self.sizes:   # it goes on with its other checks, and what they say helps
            self.sizes, self.since = sizes, time.monotonic()
        elif time.monotonic() - self.since >= SILENCE and said_fail(*self.files):
            return 'silent'
        return ''


class Runner:
    def __init__(self, options: argparse.Namespace):
        self.options, self.repo, self.output = options, options.repo, options.output
        manifest = json.loads((self.repo / GODOT / 'Tests/smokes.json').read_text(encoding='utf-8'))
        self.smokes: dict[str, dict] = manifest['smokes']
        self.wanted = engine_run.choose(options.smokes or ','.join(name for name, entry in self.smokes.items() if options.timings and entry.get('timings')),
                                        self.smokes, 'smokes.json')
        self.renderers = engine_run.split_names(options.renderers)
        self.project, self.plain_project = self.output / 'project', self.output / 'project-plain'
        self.logs, self.artifacts = self.output / 'logs', self.output / 'artifacts'
        self.test_program: Path | None = None
        self.results: list[Result] = []

    def build_test_program(self) -> None:
        """For driver smokes, before the engine lock (a .NET build is no engine job)."""
        if any(self.smokes[name].get('driver') for name in self.wanted):
            self.test_program = engine_run.test_binary(self.options.test_bin or self.output / 'testbin', self.repo)

    # --- The projects ------------------------------------------------------------------------------------------------
    def stage(self) -> None:
        """The GDExtension and the addon scripts, laid out as the smokes load them. Recreated each run: staged copies of
        smokes and fixtures go stale."""
        godot, project = self.repo / GODOT, engine_run.new_folder(self.project)
        self.logs.mkdir(parents=True, exist_ok=True)
        (project / 'bin').mkdir()
        built = max(self.options.build_dir.rglob(EXTENSION), key=lambda path: path.stat().st_mtime, default=None)
        if not built:
            raise RunError(f'{EXTENSION} was not found under {self.options.build_dir}; build the GDExtension first.')
        shutil.copy2(built, project / 'bin')
        warn_when_old(built, self.repo, self.options.build_dir)
        for source in [godot / 'liberafx.gdextension', godot / 'icon.png', godot / 'plugin.cfg', *godot.glob('liberafx_*.gd')]:
            shutil.copy2(source, project)
        shutil.copytree(godot / 'shaders', project / 'addons/liberafx/shaders')
        # Smokes with "extension": false run in a copy without the GDExtension (an imported project loads it).
        for target in (project, engine_run.new_folder(self.plain_project)):
            for source in [godot / 'Tests/project.godot', *(godot / 'Tests').glob('*.gd')]:
                shutil.copy2(source, target)
        print(f'Staged {project} (GDExtension {built}, built {datetime.datetime.fromtimestamp(built.stat().st_mtime):%F %T})')

    def import_project(self) -> None:
        """One import pass registers the extension and imports textures and shader includes."""
        self.run([str(self.options.godot_exe), '--headless', '--path', str(self.project), '--import'], self.logs / 'import.log', 300, {})

    # --- One smoke ---------------------------------------------------------------------------------------------------
    def run(self, command: list[str], log: Path, seconds: int, variables: dict[str, str | None]) -> Exit:
        errors = Path(f'{log}.err')
        with open(log, 'wb') as out, open(errors, 'wb') as err:
            process = engine_run.start(command, stdout=out, stderr=err, env=engine_run.environment(variables))
            return engine_run.say_end(log.stem, engine_run.wait(process, seconds, watch=Watch(log, errors)))

    def run_smoke(self, name: str) -> None:
        entry = self.smokes[name]
        if entry.get('skip'):
            self.results.append(Result(name, 'SKIP', detail=entry['skip'], variant='-'))
            return
        root = self.plain_project if entry.get('extension') is False else self.project
        artifacts = self.artifacts / name
        artifacts.mkdir(parents=True, exist_ok=True)
        missing = engine_run.copy_listed(entry.get('files', []), self.options.fixtures, root)
        missing += engine_run.copy_listed(entry.get('repoFiles', []), self.repo, root)
        if missing:
            self.results.append(Result(name, 'FAIL', detail=f"fixture missing: {', '.join(missing)}", variant='-'))
            return
        if entry.get('sharedTests'):
            engine_tests.prepare(self.repo, engine_run.new_folder(artifacts), self.options.fixtures)
        values = {'{fixtures}': self.options.fixtures, '{artifacts}': artifacts, '{repo}': self.repo, '{project}': root,
                  '{godot}': self.options.godot_exe, '{dll}': self.project / 'bin' / EXTENSION}

        def expand(text: str) -> str:
            for placeholder, value in values.items():
                text = text.replace(placeholder, str(value))
            return text
        if entry.get('driver'):
            self.run_driver(name, entry, [expand(text) for text in entry['driver']])
        else:
            for method, driver in self.runs(entry):
                self.run_renderer(name, entry, root, method, driver, expand)

    def runs(self, entry: dict) -> list[tuple[str, str]]:
        """The (rendering method, rendering driver) pairs of a smoke."""
        methods = entry.get('renderers') or ['mobile']
        if self.options.rendering_driver:
            runs = [(method, self.options.rendering_driver) for method in methods if entry.get('window') and method != 'gl_compatibility']
        else:
            runs = [(method, '') for method in methods] + [(method, 'd3d12') for method in entry.get('d3d12', [])]
        return [run for run in runs if not self.renderers or run[0] in self.renderers]

    def run_driver(self, name: str, entry: dict, arguments: list[str]) -> None:
        """The editor test binary plays the editor's side and starts Godot (headless) itself, with an isolated data root and
        temp folder under the work folder."""
        data, temp = (str(engine_run.new_folder(self.output / kind / name)) for kind in ('data', 'tmp'))
        variables = {'LIBERAFX_DATA_ROOT': data, 'LIBERAFX_PREVIEW_LOOPBACK_ONLY': '1', 'TEMP': temp, 'TMP': temp, 'TMPDIR': temp}
        self.measure(name, entry, 'driver', name, self.logs / f'{name}.driver.log', [str(self.test_program), *arguments], variables)

    def run_renderer(self, name: str, entry: dict, root: Path, method: str, driver: str, expand) -> None:
        label = f'{method}.{driver}' if driver else method   # names the log, the captures and the result
        command = [str(self.options.godot_exe)]
        if not entry.get('window'):
            command.append('--headless')
        command += ['--path', str(root), '--rendering-method', method]
        if driver:
            command += ['--rendering-driver', driver]
        if not entry.get('realTime'):
            command += ['--fixed-fps', '60']
        command += ['--script', f'res://{name}.gd']
        if entry.get('args'):
            command += ['--', *(expand(text) for text in entry['args'])]
        variables = {key: expand(value) for key, value in entry.get('env', {}).items()}
        self.measure(name, entry, label, f'{name}.{label}', self.logs / f'{name}.{label}.log', command, variables, driver)

    def wrong_answers(self, records: Path, label: str) -> list[str]:
        """#602: the renderers before this one left their folders beside its own."""
        earlier = [folder.name for folder in records.iterdir() if folder.is_dir()] if records.is_dir() else []
        return engine_tests.wrong_answers(self.repo, records, expect=[*earlier, f"godot.{label.split('.')[0]}"])

    def measure(self, name: str, entry: dict, label: str, capture: str, log: Path, command: list[str], variables: dict, driver: str = '') -> None:
        seconds = entry.get('timeoutSeconds') or 180
        # #279: the smoke's images go to <captures>/godot/<smoke>.<renderer>; timed smokes never capture.
        folder = None if entry.get('timed') or self.options.timings else test_captures.open_capture(self.options.capture_name, capture)
        begin = time.monotonic()
        timings = {'LIBERAFX_SMOKE_TIMINGS': '1' if self.options.timings else None}   # never one left over from the caller
        ended = self.run(command, log, seconds, {**variables, **engine_run.capture_variable(folder), **timings})
        result = Result(name, 'PASS' if ended.passed else 'FAIL', round(time.monotonic() - begin), variant=label)
        if not ended.passed:
            result.detail = {'timeout': f'timeout after {seconds}s; {log}', 'script error': f'script error; {log}.err',
                             'silent': f'ended {SILENCE:g}s after its last output, as it had printed FAIL; {log}', '': f'{ended.text()}; {log}'}[ended.why]
        elif script_error(Path(f'{log}.err')):   # it ended by itself before the watch looked
            result.result, result.detail = 'FAIL', f'exit 0, but a script error ended some of its checks; {log}.err'
        elif said_fail(log, Path(f'{log}.err')):   # a check failed, and the smoke forgot to end with another code
            result.result, result.detail = 'FAIL', f'exit 0, but it printed FAIL; {log}'
        elif reported := engine_errors(Path(f'{log}.err'), entry.get('engineErrors', [])):
            result.result = 'FAIL'
            result.detail = (f"exit 0, but Godot reported {len(reported)} error(s) that smokes.json does not expect: {' / '.join(reported[:3])}; {log}.err")
        elif entry.get('sharedTests') and (wrong := self.wrong_answers(self.artifacts / name, label)):
            result.result, result.detail = 'FAIL', f"{len(wrong)} wrong answer(s): {' / '.join(wrong)}"
        elif entry.get('sharedTests') and (why := engine_tests.not_asked(engine_tests.load(self.repo / 'Tests/Engines'), f"godot.{label.split('.')[0]}")):
            result.detail = f'nothing was asked here: {why}'
        if result.result == 'FAIL':
            result.detail += child_crash(log)
        test_captures.complete_capture(folder, result.result == 'FAIL')
        skip = engine_run.first_skip(log, name) if result.result == 'PASS' else None
        if driver == 'd3d12':
            # A smoke whose checks do not look at the picture can end with 0 after Godot lost the D3D12 device: not a pass.
            errors = Path(f'{log}.err')
            if ended.passed and re.search(rb'Close failed with error|0x887a0005', errors.read_bytes(), re.IGNORECASE):
                result.result, result.detail, skip = 'FAIL', f'Direct3D 12 device lost; {errors}', None
            skip = self.without_d3d12(log) or skip
        if skip:
            result.result, result.condition, result.detail = 'SKIP', skip.condition, f'{{{skip.condition}}} {skip.reason}'
        self.results.append(result)
        print(f'{result.result} {name} ({label}) {result.seconds}s {result.detail}')
        if result.result == 'FAIL':
            engine_run.print_tail(test_skips.read_log(log)[-12:])
            engine_run.print_tail(first_errors(Path(f'{log}.err')))   # push_error, and with it every failed check, writes only there

    @staticmethod
    def without_d3d12(log: Path) -> test_skips.Skip | None:
        """Without Direct3D 12 Godot falls back to Vulkan and names it in its first lines: that run did not test D3D12."""
        device = next((line for line in test_skips.read_log(log)[:20] if ' - Using Device' in line), '')
        if not device or device.startswith('D3D12 '):
            return None
        return test_skips.Skip('', 'gpu:d3d12', f'Godot could not use Direct3D 12 here and ran with: {device}')

    def finish(self) -> int:
        engine_run.refuse_skips('godot', self.results)
        rows = [{'Smoke': result.test, 'Renderer': result.variant, 'Result': result.result, 'Seconds': result.seconds,
                 'Detail': result.detail, 'Condition': result.condition} for result in self.results]
        return engine_run.finish('Godot smokes', rows, self.output)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    folder = {'type': files.full_path, 'required': True}
    parser.add_argument('--godot-exe', **folder)
    parser.add_argument('--build-dir', **folder)
    parser.add_argument('--fixtures', **folder)
    parser.add_argument('--output', **folder)
    parser.add_argument('--smokes', default='', help='default: all; with --timings those that have timings')
    parser.add_argument('--timings', action='store_true', help='full timings (steady state, ms per frame), under the measuring lock')
    parser.add_argument('--renderers', default='')
    parser.add_argument('--rendering-driver', choices=['', 'd3d12'], default='')
    parser.add_argument('--test-bin', type=files.full_path)
    # #279: the folder under LIBERAFX_TEST_CAPTURES (set by Select-Tests for full engine runs) for this engine version.
    parser.add_argument('--capture-name', default='godot')
    parser.add_argument('--repo', type=files.full_path, default=paths.REPOSITORY)
    options = parser.parse_args()
    engine_run.open_output()
    crash_dialogs.disable_crash_dialogs()   # a crashed engine exits at once instead of waiting on the Windows crash dialog
    locks = engine_lock.EngineLocks()
    try:
        runner = Runner(options)
        runner.build_test_program()
        if options.timings:   # they need a quiet machine (#269), so the measuring lock comes first
            locks.enter('measure', 'Godot timings')
        with locks.held('godot', 'Godot smoke run'):
            memory_watch.wait_for_memory('godot')
            runner.stage()
            runner.import_project()
            for name in runner.wanted:
                runner.run_smoke(name)
        code = runner.finish()
    except engine_lock.NotQuiet as error:
        print(error, file=sys.stderr)
        return quiet.NOT_STARTED
    except (RunError, engine_lock.LockTimeout) as error:
        print(error, file=sys.stderr)
        return 1
    finally:
        locks.exit('measure')
    return code or (quiet.DISTURBED if locks.disturbed else 0)


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
