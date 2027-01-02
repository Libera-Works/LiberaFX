"""Regenerates every compiler fixture the engine suites and the native ctest consume into one folder (deleted first).

  python regen-fixtures.py <output folder>

Environment: LIBERAFX_TEST_BIN (folder with the built CommentImageSmokeTests), LIBERAFX_DATA_ROOT, LIBERAFX_PREVIEW_NATIVE_LIBRARY.
The folder is also the native ctest's LIBERAFX_RUNTIME_FIXTURE_ROOT. Each step's full output is kept in <output>/_logs.
Several writers run at a time (LIBERAFX_FIXTURE_JOBS, else a quarter of the processors, at most 8), each with an empty data
folder of its own, so no writer sees what another one left.
A step that ends with an error runs once more, after what it wrote is deleted, and a pass then is told in a line of its own, never
hidden. A timeout, a step that builds and one that writes beside its own input get no second attempt.
Two runs write the same bytes (on Windows), so a difference between two folders is a real change. A few writers run twice to check it.
Exits 1 and names every failed step when any generator or tool (the converter build included) fails."""
import concurrent.futures
import dataclasses
import os
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import engine_run, files, fixture_cache, paths, processes

# The fixture writers of the test program, in this order: [switch, output under the folder, more arguments].
WRITERS = [
    ['--particle-sprite', 'particle-sprite'],
    ['--real-rhi-fixtures', 'rhi'],
    ['--cpu-particle-fixture', 'cpu'],
    ['--particle-goal-fixtures', 'goal'],
    ['--spawn-timing-fixtures', 'spawn-timing'],
    ['--finish-fixtures', 'finish'],
    ['--fixed-step-fixtures', 'fixed-step'],
    ['--spread-births-fixtures', 'spread-births'],
    ['--particle-stay-fixtures', 'particle-stay'],
    ['--morph-color-fixtures', 'morph'],
    ['--constraint-fixtures', 'constraint'],
    ['--procedural-fixtures', 'procedural'],
    ['--topology-fixtures', 'topo'],
    ['--scene-depth-fixtures', 'sd'],
    ['--world-field-fixtures', 'wf'],
    ['--preview-lines', 'lines'],
    ['--emitter-delta-fixtures', 'emitter-delta'],
    ['--gpu-modules-fixtures', 'gpu-modules'],
    ['--project-shader-fixtures', 'project-shader'],
    ['--visual-check-fixtures', 'visual-check'],
    ['--moving-home-fixtures', 'moving-home'],
    ['--shared-chandelier-fixtures', 'shared-chandelier'],
    ['--shared-chains-fixtures', 'shared-chains'],
    ['--engine-content-fixtures', 'engine-content'],
    ['--two-point-transform', 'two-point'],
    # #151 Libera.GPU.CpuSprites.Parity reads the 1k fountain (also the LiberaComparison.* benchmark fixtures).
    ['--engine-comparison-fixtures', 'comparison'],
    ['--solar-system', 'solar'],
    ['--post-process-fixtures', 'pp'],
    ['--render-target-fixtures', 'rt'],
    ['--draw-order-fixtures', 'draw-order'],
    ['--effect-node-fixtures', 'effect-node'],
    ['--bounds-fixtures', 'bounds'],
    ['--units-fixtures', 'units'],
    ['--fluid-2d-fixtures', 'f2d'],
    ['--model-draw', 'model-draw'],
    ['--gpu-model-fixture', 'gpu-model.lfxp'],
    ['--material-parameter-fixtures', 'material-parameters'],
    ['--gpu-particle-sort-fixture', 'gpu-particle-sort.json'],
    ['--gpu-procedural-model-fixture', 'gpu-procedural-model.lfxp'],
    ['--driven-model-material-fixture', 'driven-gpu-model.lfxp'],
    ['--metaball-fixture', 'metaball'],
    ['--gpu-constraint-fixtures', 'gpu-constraint'],
    ['--direct-draw-fixture', 'direct-model.lfxp', 'model'],
    ['--direct-draw-fixture', 'direct-ribbon.lfxp', 'ribbon'],
    ['--direct-draw-fixture', 'direct-shrink.lfxp', 'shrink'],
    ['--direct-draw-fixture', 'direct-sprite.lfxp', 'sprite'],
    ['--direct-draw-fixture', 'vertex-animation.lfxp', 'animation'],
    ['--direct-draw-fixture', 'vertex-animation-gpu.lfxp', 'gpu-animation'],
    ['--particle-sample-fixtures', 'samples'],
    ['--particle-material-fixtures'],
    ['--preview-debug', 'preview'],
    ['--authored-quality', 'quality'],
    ['--live-game-fixtures', 'live'],
    ['--authored-lifecycle', 'lifecycle'],
    ['--spawnable-hierarchy-fixtures', 'hier'],
    ['--game-io'],
    ['--global-game-io-fixtures', 'globals'],
    ['--spawnable-package-binary', 'spawnable/spawnable.lfxp'],
    ['--spawnable-adapter-fixtures', 'adapter'],
    ['--spawnable-hierarchy-extra-fixtures', 'hier-extra'],
    ['--point-set-fixtures', 'point-set'],
    ['--asset-pick', 'asset-pick'],
    ['--written-picture-sprite', 'written-picture'],
    ['--unity-gpu-fixtures', 'unity-gpu'],
    ['--model-material-animation', 'model-material'],
    ['--billboard-groups', 'billboard'],
    ['--signal-timeline-fixtures', 'timeline'],
    ['--fireworks-fixtures', 'fireworks'],
    # Native ctest fixtures (Core/CMakeLists.txt).
    ['--particle-benchmark-fixtures', 'batch'],
    ['--cpu-particle-fixture', 'fallback'],
    ['--int32'],
    ['--logical-signals', 'logical'],
    ['--emission-graphs', 'emission'],
    ['--debugger-fixtures', 'debugger'],
    ['--render-graph-fixtures', 'render-graph'],
    ['--runtime-enum-branches', 'enum-branch'],
    ['--fluid-3d-fixtures', 'f3d'],
]
# Tests that write their fixtures only when a variable names the folder.
FOLDER_VARIABLES = {
    '--particle-material-fixtures': ('LIBERAFX_PARTICLE_MATERIAL_FIXTURES', 'pm'),
    '--game-io': ('LIBERAFX_INSTANCE_GAMEIO_FIXTURES', 'gameio'),
    '--int32': ('LIBERAFX_INT32_FIXTURE_DIR', 'int32'),
}
_STACK_LINE = re.compile(r'^\s*at (System\.|Avalonia)')


# The writers that take longest start first; the order changes only the time.
SLOWEST = ('--particle-sample-fixtures', '--particle-sprite', '--model-draw')
# Short ones that write projects with their undo history, packages and JSON: they run twice and must write the same bytes.
TWICE = ('--authored-quality', '--signal-timeline-fixtures', '--authored-lifecycle')


@dataclasses.dataclass
class Step:
    label: str
    command: list[str]
    seconds: int = 0
    variables: dict[str, str] = dataclasses.field(default_factory=dict)
    writes: Path | None = None   # all that it writes, for the second attempt; None: it gets none
    number: int = 0


class Steps:
    def __init__(self, output: Path, data: Path):
        self.output, self.logs, self.data = output, output / '_logs', data
        self.count, self.failed = 0, []
        self.chains: list[list[Step]] = []
        self.printing = threading.Lock()

    def add(self, *chain: Step) -> None:
        """Steps that run one after the other, because a later one needs an earlier one's file or build."""
        for step in chain:
            self.count += 1
            step.number = self.count
        self.chains.append(list(chain))

    def run(self, jobs: int, first: int = 0) -> None:
        chains = sorted(self.chains[first:], key=lambda chain: len(chain) == 1 and chain[0].label.split()[0] not in SLOWEST)
        with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
            for done in [pool.submit(self.run_chain, chain) for chain in chains]:
                done.result()
        self.failed = [f'{step.label} ({how})' for step, how in sorted(self.failed, key=lambda item: item[0].number)]

    def run_chain(self, chain: list[Step]) -> None:
        for step in chain:
            self.run_step(step)

    def run_step(self, step: Step) -> None:
        """Runs one step and records a failure. A program that ended with an error gets one more attempt, without what it left behind."""
        first, log = self.attempt(step)
        if first.passed:
            return
        if step.writes and not first.why:
            remove_output(step.writes)
            second, _ = self.attempt(step, '-second')
            if second.passed:
                with self.printing:
                    print(f'{fixture_cache.SECOND_ATTEMPT}{step.label} ({first.text()} at the first; log: {log})')
                return
        self.failed.append((step, f'{first.why} after {step.seconds}s' if first.why else first.text()))

    def attempt(self, step: Step, name: str = '') -> tuple[engine_run.Exit, Path]:
        """Runs a step in an empty data folder, keeps its output in _logs, prints its last lines."""
        log = self.logs / f"{step.number:02}-{re.sub('[^A-Za-z0-9._-]', '_', step.label)[:60]}{name}.log"
        data, begin = self.data / f'{step.number:02}{name}', time.monotonic()
        temporary = data / 'temp'
        temporary.mkdir(parents=True)
        with open(log, 'wb') as out:
            process = engine_run.start(step.command, stdout=out, stderr=subprocess.STDOUT, cwd=paths.REPOSITORY,
                                       env=engine_run.environment({'LIBERAFX_DATA_ROOT': str(data), 'TEMP': str(temporary), 'TMP': str(temporary), **step.variables}))
            ended = engine_run.wait(process, step.seconds)
        lines = log.read_text(encoding='utf-8', errors='replace').splitlines()
        with self.printing:
            print(f'== {step.label} ({time.monotonic() - begin:.1f}s)')
            for line in [line for line in lines if not _STACK_LINE.match(line)][-2:]:
                print(line)
            if not ended.passed:
                how = f'{ended.why} after {step.seconds}s' if ended.why else ended.text()
                print(f'!! FAILED ({how}): {step.label} (log: {log})', file=sys.stderr)
        return ended, log


def remove_output(path: Path) -> None:
    """A folder, or a file with those that a writer puts beside it under the same name."""
    if path.is_dir():
        files.remove_tree(path)
    for file in path.parent.glob(f'{path.stem}.*'):
        if file.is_file():
            file.unlink()


def writer(out: Path, program: Path, switch: str, *rest: str) -> Step:
    arguments = [str(out / rest[0]), *rest[1:]] if rest else []
    # The ids of a writer are the same in every run (Tests/SteadyIds.cs), and its temporary files are beside nobody else's (run_step).
    variables = {'LIBERAFX_FIXTURE_IDS': ' '.join([switch, *rest])}
    if switch in FOLDER_VARIABLES:
        name, folder = FOLDER_VARIABLES[switch]
        variables[name] = str(out / folder)
    written = FOLDER_VARIABLES[switch][1] if switch in FOLDER_VARIABLES else rest[0].partition('/')[0]
    return Step(' '.join([switch, *rest]), [str(program), switch, *arguments], 900, variables, out / written)


def check_twice(steps: Steps, program: Path) -> None:
    """Runs TWICE again into another folder and compares. What differs is an id, a time, a path or an order that only one run has."""
    if not processes.WINDOWS:   # the ids are new in every run there
        return
    again = steps.data / 'again'
    again.mkdir()
    first = len(steps.chains)
    for entry in WRITERS:
        if entry[0] in TWICE:
            steps.add(dataclasses.replace(writer(again, program, *entry), label=f'{entry[0]} {entry[1]}, again', writes=None))
    steps.run(len(TWICE), first)
    different = fixture_cache.differences(steps.output, again, [entry[1] for entry in WRITERS if entry[0] in TWICE])
    steps.failed += [f'{path} is not the same in two runs' for path in different]


# #327: the engine tests need a function that does not compile, which the converter refuses where the compiler for the check is installed.
UNCHECKED = {'LIBERAFX_SHADER_CHECK': 'off'}


def add_fixtures(steps: Steps, program: Path) -> None:
    """The writers of the test program, and the fixtures made by other tools (Godot smokes, Unity GPU checks)."""
    out, repo = steps.output, paths.REPOSITORY
    (out / 'clock').mkdir()
    tests = repo / 'Plugins/Godot/Tests'
    # One chain: "dotnet run" builds, and these projects share folders, so only the first run of each builds. Release: what the test
    # binary's build made already.
    converter, gpu_tests = ([['dotnet', 'run', *no_build, '-c', 'Release', '--project', str(repo / project), '--'] for no_build in ([], ['--no-build'])]
                            for project in ('Converter/Cli', 'Converter/Gpu.Tests'))
    built = [Step('converter: clock', [*converter[0], 'convert', str(tests / 'clock.lfxproj'), str(out / 'clock/clock.lfxp')])]
    # #74: samples as a user converts them without the editor, for the engines to import and play.
    built.append(Step('converter: samples', [*converter[1], 'batch', '--list', str(repo / 'Tests/Fixtures/converted-effects.txt'), str(out / 'converted')]))
    for name in ('good', 'broken', 'changed'):   # #326: the interpreter with the shader function of the pack that the writer left there
        pack = out / 'project-shader' / name
        for engine, folder in (('godot', pack), ('unity', pack / 'unity/Resources')):
            if (name, engine) != ('changed', 'unity'):  # #327: Unity's test edits the list instead, its compiler needs minutes for a shader
                built.append(Step(f'converter: project interpreter ({name}, {engine})', [*converter[1], 'shaders', '--root', str(repo), '--engine', engine,
                    '--project', str(pack / 'project.lfxsettings'), '--nodes', str(pack), '--outdir', str(folder)], variables=UNCHECKED if name == 'broken' else {}))
    sample = repo / 'Samples/NodePack.Studio'   # #329: as its page says
    pack = ['--project', str(sample / 'project.lfxsettings'), '--nodes', str(sample / 'nodes')]
    built += [Step('converter: sample node pack', [*converter[1], 'batch', str(sample / 'effects'), str(out / 'node-pack-sample'), '--force', *pack]),
              Step('converter: sample node pack, interpreter', [*converter[1], 'shaders', '--root', str(repo), '--engine', 'godot', *pack, '--outdir', str(out / 'node-pack-sample/godot')])]
    built += [Step('gpu-core export', [*gpu_tests[0], '--export', str(out / 'gpu-core')]),
              Step('gpu-fluid export', [*gpu_tests[1], '--export-fluid', str(out / 'gpu-fluid')])]
    follows = {'--project-shader-fixtures': built}
    for entry in WRITERS:
        steps.add(writer(out, program, *entry), *follows.pop(entry[0], []))
    assert not follows, f'no writer {list(follows)}'


def jobs() -> int:
    """Not one per processor: other builds and tests run on the same machine, and a writer uses more than one."""
    return max(1, int(os.environ.get('LIBERAFX_FIXTURE_JOBS') or min(8, (os.cpu_count() or 4) // 4)))


def main() -> int:
    engine_run.open_output()
    if len(sys.argv) != 2 or sys.argv[1].startswith('-'):
        print(__doc__, file=sys.stderr)
        return 2
    for name in ('LIBERAFX_TEST_BIN', 'LIBERAFX_DATA_ROOT'):
        if not os.environ.get(name):
            print(f'regen-fixtures: set {name}.', file=sys.stderr)
            return 2
    output = files.full_path(sys.argv[1])
    program = files.full_path(os.environ['LIBERAFX_TEST_BIN']) / processes.program_name('CommentImageSmokeTests')
    if not program.is_file():
        print(f'regen-fixtures: {program} does not exist; build Tests/CommentImageSmokeTests.csproj first.', file=sys.stderr)
        return 2
    begin, steps = time.monotonic(), Steps(output, engine_run.new_folder(files.full_path(os.environ['LIBERAFX_DATA_ROOT']) / 'fixture-writers'))
    engine_run.new_folder(output)
    steps.logs.mkdir()
    add_fixtures(steps, program)
    steps.run(jobs())
    if not steps.failed:
        check_twice(steps, program)
    if steps.failed:
        print(f'regen-fixtures: {len(steps.failed)} step(s) failed; the fixtures in {output} are incomplete:', file=sys.stderr)
        for step in steps.failed:
            print(f'  - {step}', file=sys.stderr)
        return 1
    print(f'Fixtures written to {output} ({steps.count} steps in {time.monotonic() - begin:.0f}s)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
