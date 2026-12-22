"""Regenerates every compiler fixture the engine suites and the native ctest consume into one folder (deleted first).

  python regen-fixtures.py <output folder>

Environment: LIBERAFX_TEST_BIN (folder with the built CommentImageSmokeTests), LIBERAFX_DATA_ROOT, LIBERAFX_PREVIEW_NATIVE_LIBRARY.
The folder is also the native ctest's LIBERAFX_RUNTIME_FIXTURE_ROOT. Each step's full output is kept in <output>/_logs.
Exits 1 and names every failed step when any generator or tool (the converter build included) fails."""
import os
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import engine_run, files, paths, processes

# The fixture writers of the test program, in this order: [switch, output under the folder, more arguments].
WRITERS = [
    ['--particle-sprite', 'particle-sprite'],
    ['--real-rhi-fixtures', 'rhi'],
    ['--cpu-particle-fixture', 'cpu'],
    ['--particle-goal-fixtures', 'goal'],
    ['--spawn-timing-fixtures', 'spawn-timing'],
    ['--finish-fixtures', 'finish'],
    ['--fixed-step-fixtures', 'fixed-step'],
    ['--morph-color-fixtures', 'morph'],
    ['--constraint-fixtures', 'constraint'],
    ['--procedural-fixtures', 'procedural'],
    ['--topology-fixtures', 'topo'],
    ['--scene-depth-fixtures', 'sd'],
    ['--world-field-fixtures', 'wf'],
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
    ['--particle-samples'],
    ['--cpu-particles'],
    ['--preview-debug', 'preview'],
    ['--authored-quality', 'quality'],
    ['--live-game-fixtures', 'live'],
    ['--authored-lifecycle', 'lifecycle'],
    ['--spawnable-hierarchy-fixtures', 'hier'],
    ['--game-io'],
    ['--spawnable-package-binary', 'spawnable/spawnable.lfxp'],
    ['--spawnable-adapter-fixtures', 'adapter'],
    ['--spawnable-hierarchy-extra-fixtures', 'hier-extra'],
    ['--point-set-fixtures', 'point-set'],
    ['--asset-pick', 'asset-pick'],
    ['--unity-gpu-fixtures', 'unity-gpu'],
    ['--model-material-animation', 'model-material'],
    ['--billboard-groups', 'billboard'],
    ['--signal-timeline', 'timeline'],
    ['--fireworks-fixtures', 'fireworks'],
    ['--source-batch-contracts'],
    # Native ctest fixtures (Core/CMakeLists.txt).
    ['--particle-benchmark-fixtures', 'batch'],
    ['--cpu-particle-fixture', 'fallback'],
    ['--int32'],
    ['--debugger-fixtures', 'debugger'],
    ['--render-graph', 'render-graph'],
    ['--runtime-enum-branches', 'enum-branch'],
    ['--fluid-3d-fixtures', 'f3d'],
]
# Tests that write their fixtures only when a variable names the folder.
FOLDER_VARIABLES = {
    '--particle-samples': ('LIBERAFX_AUTHORING_SAMPLE_FIXTURES', 'samples'),
    '--cpu-particles': ('LIBERAFX_PARTICLE_MATERIAL_FIXTURES', 'pm'),
    '--game-io': ('LIBERAFX_INSTANCE_GAMEIO_FIXTURES', 'gameio'),
    '--source-batch-contracts': ('LIBERAFX_SKELETAL_FIXTURES', 'skeletal'),
    '--int32': ('LIBERAFX_INT32_FIXTURE_DIR', 'int32'),
}
# #280: the Unreal skeletal check reads UnrealAnimatedSkeletalSpaces.lfxp, bound to a bone of the engine's tutorial mannequin
# (run-ue-tests passes that mesh and clip), so it always runs.
BONE_VARIABLE, BONE_PATH = 'LIBERAFX_UNREAL_TEST_BONE_PATH', 'Root/pelvis/thigh_r/calf_r/foot_r'
_STACK_LINE = re.compile(r'^\s*at (System\.|Avalonia)')


class Steps:
    def __init__(self, output: Path):
        self.output, self.logs = output, output / '_logs'
        self.count, self.failed = 0, []

    def run(self, label: str, command: list[str], seconds: int = 0, variables: dict[str, str] | None = None) -> None:
        """Runs one step, keeps its output in _logs, prints its last lines, records a failure."""
        self.count += 1
        log = self.logs / f"{self.count:02}-{re.sub('[^A-Za-z0-9._-]', '_', label)[:60]}.log"
        print(f'== {label}')
        with open(log, 'wb') as out:
            process = engine_run.start(command, stdout=out, stderr=subprocess.STDOUT, cwd=paths.REPOSITORY,
                                       env=engine_run.environment(variables or {}))
            ended = engine_run.wait(process, seconds)
        lines = log.read_text(encoding='utf-8', errors='replace').splitlines()
        for line in [line for line in lines if not _STACK_LINE.match(line)][-2:]:
            print(line)
        if not ended.passed:
            how = f'{ended.why} after {seconds}s' if ended.why else ended.text()
            print(f'!! FAILED ({how}): {label} (log: {log})', file=sys.stderr)
            self.failed.append(f'{label} ({how})')


def write_fixtures(steps: Steps, program: Path) -> None:
    out = steps.output
    for switch, *rest in WRITERS:
        arguments = [str(out / rest[0]), *rest[1:]] if rest else []
        variables = {BONE_VARIABLE: os.environ.get(BONE_VARIABLE) or BONE_PATH} if switch == '--source-batch-contracts' else {}
        if switch in FOLDER_VARIABLES:
            name, folder = FOLDER_VARIABLES[switch]
            variables[name] = str(out / folder)
        steps.run(' '.join([switch, *rest]), [str(program), switch, *arguments], 900, variables)


def write_tool_fixtures(steps: Steps) -> None:
    """Fixtures made by other tools (Godot smokes, Unity GPU checks)."""
    out, repo = steps.output, paths.REPOSITORY
    for folder in ('ribbon', 'clock'):
        (out / folder).mkdir(exist_ok=True)
    tests = repo / 'Plugins/Godot/Tests'
    ribbon = [sys.executable, str(tests / 'CreateRibbonSmokeFixture.py'), '--base-package', str(out / 'spawnable/spawnable.adapter.lfxp')]
    steps.run('ribbon fixture', [*ribbon, '--output-package', str(out / 'ribbon/ribbon.lfxp')])
    steps.run('camera-failure-plane fixture', [*ribbon, '--output-package', str(out / 'ribbon/camera-failure-plane.lfxp'), '--camera-facing', '--include-model'])
    steps.run('converter: clock', ['dotnet', 'run', '--project', str(repo / 'Converter/Cli'), '--', 'convert', str(tests / 'clock.lfxproj'), str(out / 'clock/clock.lfxp')])
    for name in ('good', 'broken', 'changed'):   # #326: the interpreter with the shader function of the pack that the writer left there
        pack = out / 'project-shader' / name
        steps.run(f'converter: project interpreter ({name})', ['dotnet', 'run', '--project', str(repo / 'Converter/Cli'), '--', 'shaders', '--root', str(repo),
                  '--project', str(pack / 'project.lfxsettings'), '--nodes', str(pack), '--outdir', str(pack)])
    gpu_tests = ['dotnet', 'run', '--project', str(repo / 'Converter/Gpu.Tests'), '--']
    steps.run('gpu-core export', [*gpu_tests, '--export', str(out / 'gpu-core')])
    steps.run('gpu-fluid export', [*gpu_tests, '--export-fluid', str(out / 'gpu-fluid')])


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
    begin, steps = time.monotonic(), Steps(output)
    engine_run.new_folder(output)
    steps.logs.mkdir()
    write_fixtures(steps, program)
    write_tool_fixtures(steps)
    if steps.failed:
        print(f'regen-fixtures: {len(steps.failed)} step(s) failed; the fixtures in {output} are incomplete:', file=sys.stderr)
        for step in steps.failed:
            print(f'  - {step}', file=sys.stderr)
        return 1
    print(f'Fixtures written to {output} ({steps.count} steps in {time.monotonic() - begin:.0f}s)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
