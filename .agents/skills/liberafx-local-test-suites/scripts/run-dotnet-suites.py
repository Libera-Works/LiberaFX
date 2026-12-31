"""Runs every .NET smoke suite except fixture writers and engine-bound switches.

  python run-dotnet-suites.py <results folder> [--switch ...]

With switches after the results folder, only those run (Select-Tests passes the switches of the selected features); without
them, every suite runs. A named switch is never dropped: one the test program does not have is reported as failed. A run that
ran no suite fails (#305). Exit code 1 when a suite failed; the last lines name the failures.
Environment: LIBERAFX_TEST_BIN, LIBERAFX_PREVIEW_NATIVE_LIBRARY (LIBERAFX_NATIVE_TEST_LIBRARY defaults to it),
LIBERAFX_DOTNET_JOBS (parallel suites, default 8; 1 = one at a time).
Built here when a suite that needs them runs: the converter (LIBERAFX_CONVERTER_EXE, unless it is set) and the sample
extensions and inspectors. A failed build is a failure of the run.
Skips: a check the machine cannot run prints "LIBERA-SKIP {condition} reason" (Tests/TestEnvironment.cs); the end of the
output counts and lists them.
Speed (#176): the slowest suites start first (dotnet-suite-times.txt next to this script; each run writes <results>/times.txt
in the same format, copy it over to refresh), and --shader-sdk runs from the built test binary alongside them.
Each suite gets its own data root under <results>/data: suites that create projects collide in a shared one ("Project names
must be unique"). A suite that fails in parallel is run again alone at the end. It is reported as "parallel-only" when it
passes alone, so a clash between suites is visible instead of being counted as a pass."""
import collections
import concurrent.futures
import os
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import engine_run, files, paths, processes

SHADER_SDK = '--shader-sdk'
# Not suites: fixture writers, tools and engine-bound switches. --vm-ir-* are measurement tools (#270) that write into a
# folder they are given; --*-timings print times that somebody reads; --*-child is the second process a suite starts itself
# (--recovery starts --recovery-child, with a folder, a mode and a project): without its arguments it can only fail.
_NOT_SUITES = re.compile(
    'fixture|save-sample|relayout-samples|show-graph|card-sizes|graph-open-times|godot|unity|unreal|viewer-discovery|real-rhi|live-game|write-authoring|inspector-plugins-|breakpoint|'
    'engine-parity|ui-review|audit|crash-report-extension|regenerate|past-assets-|^--vm-ir-|-timings$|-child$|^--shader-sdk$|^--all-documentation$')
# Suites the name filter above would leave out although they are tests; the other live-game switches write fixtures for engine runs.
_STILL_SUITES = {'--live-game-asset-override', '--live-game-editor-ui', '--viewer-discovery', '--crash-report-extension',
                 '--field-ui-review', '--matrix-ui-review'}
# No suite needs the OS focus or mouse: the UI suites raise Avalonia input events in process (Tests/InProcessInput.cs). Only
# the audit that reads pixels back from its window runs alone, in case it is ever selected by name.
_ALONE = {'--editor-appearance-audit'}
# Switches that take an output folder: without it the test program refuses to start (it used to fall back to its no-argument
# editor checks and report a pass for a suite that never ran).
_WITH_OUTPUT = {
    '--all-documentation', '--authored-lifecycle', '--authored-quality', '--emission-graphs', '--fireworks-lifecycle', '--model-draw',
    '--model-material-animation', '--standard-modules-ui', '--live-game-asset-override', '--live-game-editor-ui', '--field-ui-review',
    '--matrix-ui-review'}
# Programs and packages the suites load, built once before they start: name -> (the suites that need it, its project).
_BUILDS = {
    'converter': ({'--effect-binary', '--resource-identity', '--project-settings', '--linked-standard-modules', '--global-game-io', '--render-targets', '--project-shader', '--node-pack-sample',
                   '--node-pack-handler-sample', '--shipped-samples'}, 'Converter/Cli/LiberaFx.Converter.csproj'),
    'add-comment': ({'--extension-host'}, 'Samples/Extensions.AddComment/Extensions.AddComment.csproj'),
    'redmine-crash': ({'--crash-report-extension'}, 'Samples/Extensions.RedmineCrash/Extensions.RedmineCrash.csproj'),
    'inspector-rgb': ({'--inspector-plugins'}, 'Samples/Inspector.ColorRgb/Inspector.ColorRgb.csproj'),
    'inspector-hsv': ({'--inspector-plugins'}, 'Samples/Inspector.ColorHsv/Inspector.ColorHsv.csproj'),
}


def known_switches() -> set[str]:
    return set(re.findall(r'"(--[a-z0-9-]*)"', (paths.REPOSITORY / 'Tests/Program.cs').read_text(encoding='utf-8-sig')))


def every_suite(known: set[str]) -> set[str]:
    return {switch for switch in known if not _NOT_SUITES.search(switch)} | _STILL_SUITES


def known_times() -> dict[str, int]:
    path = Path(__file__).with_name('dotnet-suite-times.txt')
    return {switch: int(seconds) for seconds, switch in (line.split() for line in path.read_text().splitlines() if line.strip())}


class Runner:
    def __init__(self, output: Path, program: Path):
        self.output, self.program = output, program
        self.summary: list[str] = []         # "<exit code> <switch> [remark]": Select-Tests and the local CI read it
        self.seconds: dict[str, int] = {}
        native = os.environ['LIBERAFX_PREVIEW_NATIVE_LIBRARY']
        samples = output / 'samples'
        self.variables = {
            'LIBERAFX_NATIVE_TEST_LIBRARY': os.environ.get('LIBERAFX_NATIVE_TEST_LIBRARY') or native,
            'LIBERAFX_CONVERTER_EXE': os.environ.get('LIBERAFX_CONVERTER_EXE') or str(samples / 'converter' / processes.program_name('LiberaFxConverter')),
            'LIBERAFX_INSPECTOR_RGB_PACKAGE': str(samples / 'inspector-rgb'), 'LIBERAFX_INSPECTOR_HSV_PACKAGE': str(samples / 'inspector-hsv')}

    def clean(self) -> None:
        self.output.mkdir(parents=True, exist_ok=True)
        for folder in ('data', 'samples'):
            files.remove_tree(self.output / folder)
        for file in [*self.output.glob('*.log'), self.output / 'summary.txt']:
            file.unlink(missing_ok=True)

    def build_for(self, switches: set[str]) -> list[str]:
        """Builds what the switches need; returns the summary lines of the failed builds."""
        failed = []
        for name, (users, project) in _BUILDS.items():
            if not users & switches or name == 'converter' and os.environ.get('LIBERAFX_CONVERTER_EXE'):
                continue
            log = self.output / f'build-{name}.log'
            with open(log, 'wb') as out:
                code = subprocess.run(['dotnet', 'build', project, '-c', 'Release', '-o', str(self.output / 'samples' / name)],
                                      stdout=out, stderr=subprocess.STDOUT, cwd=paths.REPOSITORY).returncode
            if code:
                print(f'{name} build failed: see {log}', file=sys.stderr)
                failed.append(f'1 build-{name}')
        return failed

    def arguments(self, switch: str, data: Path) -> list[list[str]]:
        """The arguments of each process of a suite. Outputs go to a new folder in the suite's own data root, so parallel
        suites never share a file."""
        if switch == '--language-startup':   # one process per startup fixture: each reads the language file it found at start
            return [[mode] for mode in ('ja', 'invalid', 'unsupported', 'save-failure')]
        if switch in _WITH_OUTPUT or switch.endswith('-documentation'):
            return [[str(data / 'output')]]
        if switch == '--spawnable-package-binary':
            return [[str(data / 'output/spawnable.lfxp')]]
        sample = {'--extension-host': 'add-comment', '--crash-report-extension': 'redmine-crash'}.get(switch)
        return [[str(self.output / 'samples' / sample)] if sample else []]

    def run_one(self, switch: str) -> int:
        """Runs a suite and returns its exit code (124 = out of time)."""
        name, begin, code = switch.removeprefix('--'), time.monotonic(), 0
        data = self.output / 'data' / name
        data.mkdir(parents=True, exist_ok=True)
        # The test program finds the repository from the working directory.
        environment = engine_run.environment(self.variables, {'LIBERAFX_DATA_ROOT': str(data)})
        runs = self.arguments(switch, data)
        with open(self.output / f'{name}.log', 'wb') as log:
            for arguments in runs:
                if len(runs) > 1:
                    log.write(f"== {switch} {' '.join(arguments)}\n".encode())
                    log.flush()
                process = engine_run.start([str(self.program), switch, *arguments], stdout=log, stderr=subprocess.STDOUT,
                                           cwd=paths.REPOSITORY, env=environment)
                ended = engine_run.wait(process, 900 if switch == SHADER_SDK else 600)
                code = 124 if ended.why else ended.code or code
        self.seconds[switch] = round(time.monotonic() - begin)
        return code

    def run(self, switches: set[str], shader: bool, jobs: int) -> None:
        # Longest first, so the slow suites do not start last and leave the other jobs idle at the end. A suite missing from
        # the times file counts as slow (new suites start early).
        times = known_times()
        parallel = sorted(switches - _ALONE, key=lambda switch: (-times.get(switch, 9999), switch))
        with concurrent.futures.ThreadPoolExecutor(1) as beside, concurrent.futures.ThreadPoolExecutor(jobs) as pool:
            shader_run = beside.submit(self.run_one, SHADER_SDK) if shader else None   # compiles the HLSL outputs on its own threads
            codes = dict(zip(parallel, pool.map(self.run_one, parallel)))
            codes |= {switch: self.run_one(switch) for switch in sorted(switches & _ALONE)}
            shader_code = shader_run.result() if shader_run else None
        # Failures from the parallel pass run again, one at a time.
        for switch, code in codes.items():
            self.summary.append(self.run_again(switch) if code else f'0 {switch}')
        if shader_code is not None:
            self.summary.append(f'{shader_code} {SHADER_SDK}')
        self.check_screenshot_names()

    def run_again(self, switch: str) -> str:
        name, seconds = switch.removeprefix('--'), self.seconds[switch]
        (self.output / f'{name}.log').replace(self.output / f'{name}.parallel.log')
        files.remove_tree(self.output / 'data' / name)
        code = self.run_one(switch)
        self.seconds[switch] = seconds
        return f'{code} {switch}' if code else f'0 {switch} parallel-only (failed in parallel, passed alone; see {name}.parallel.log)'

    def check_screenshot_names(self) -> None:
        """The documentation captures must not write the same screenshot name (docs/site/images is one folder)."""
        folders = [folder for folder in self.output.glob('data/*-documentation/output') if folder.is_dir()]
        if len(folders) < 2:
            return
        names = collections.Counter(name for folder in folders for name in {file.name.lower() for file in folder.iterdir() if file.suffix.lower() == '.png'})
        twice = sorted(name for name, count in names.items() if count > 1)
        if twice:
            (self.output / 'documentation-names.log').write_text(
                'Screenshot names written by more than one documentation capture:\n' + '\n'.join(twice) + '\n', encoding='utf-8')
        self.summary.append(f'{int(bool(twice))} --documentation-names')

    def skips(self) -> list[str]:
        found = []
        for log in sorted(self.output.glob('*.log')):
            if not log.name.endswith('.parallel.log'):
                found += [f'{log.stem} {line}' for line in log.read_text(encoding='utf-8', errors='replace').splitlines() if 'LIBERA-SKIP' in line]
        return found


def show(title: str, lines: list[str]) -> None:
    print(title)
    for line in lines or ['none']:
        print(line)


def main() -> int:
    engine_run.open_output()
    if len(sys.argv) < 2 or sys.argv[1].startswith('-'):
        print(__doc__, file=sys.stderr)
        return 2
    for name in ('LIBERAFX_TEST_BIN', 'LIBERAFX_PREVIEW_NATIVE_LIBRARY'):
        if not os.environ.get(name):
            print(f'run-dotnet-suites: set {name}.', file=sys.stderr)
            return 2
    selected, known = set(sys.argv[2:]), known_switches()
    jobs = int(os.environ.get('LIBERAFX_DOTNET_JOBS') or 8)
    unknown: set[str] = set()
    if selected:
        shader, switches, unknown = SHADER_SDK in selected, selected & known - {SHADER_SDK}, selected - known - {SHADER_SDK}
    else:
        shader, switches = True, every_suite(known)
        print('not run here (fixture writers, tools and engine-bound switches):', *sorted(known - switches - {SHADER_SDK}))
    program = files.full_path(os.environ['LIBERAFX_TEST_BIN']) / processes.program_name('CommentImageSmokeTests')
    runner, begin = Runner(files.full_path(sys.argv[1]), program), time.monotonic()
    runner.clean()
    if not program.is_file():
        print(f'run-dotnet-suites: {program} does not exist; build Tests/CommentImageSmokeTests.csproj first.', file=sys.stderr)
        return 2
    problems = [f'1 {switch}' for switch in sorted(unknown)] + runner.build_for(switches)
    runner.run(switches, shader, jobs)
    summary = (runner.summary or ['1 (no suite ran)']) + problems
    (runner.output / 'summary.txt').write_text('\n'.join(summary) + '\n', encoding='utf-8')
    times = sorted(runner.seconds.items(), key=lambda item: (-item[1], item[0]))
    (runner.output / 'times.txt').write_text(''.join(f'{seconds} {switch}\n' for switch, seconds in times), encoding='utf-8')
    skips, failures = runner.skips(), [line for line in summary if not line.startswith('0 ')]
    print(f'suites: {len(summary)} in {time.monotonic() - begin:.0f}s with {jobs} jobs')
    show('parallel-only:', [line for line in summary if 'parallel-only' in line])
    print(f'skipped checks: {len(skips)}')
    for line in skips:
        print(line)
    show('failures:', failures)
    return 1 if failures else 0


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
