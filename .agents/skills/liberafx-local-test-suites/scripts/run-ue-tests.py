"""Runs the Unreal automation of LIBERA FX with every fixture argument mapped. Fixtures come from regen-fixtures.

  python run-ue-tests.py --project <project>.uproject --fixtures <regen-fixtures output> --output <work folder>
      [--engine <Unreal folder>] [--filter StartsWith:Libera] [--debug-preview engine|text]
      [--timings | --not-timing] [--renderer forward|mobile [--game] | --sm5]
      [-- <more editor arguments>]

The default filter "StartsWith:Libera" (Unreal appends the dot) is every product test, Libera.*. A plain filter is a
case-insensitive substring match, so a bare "Libera" also picked up the manual LiberaComparison.* benchmarks (when that
plugin is junctioned in) and unrelated engine tests whose names contain "deliberate".
The timing tests play a few frames of every case in a normal run, for their checks. --timings (or a filter that names Benchmark)
gives their full timings, in ms per frame, under the measuring lock.
--renderer starts the same project with another renderer (docs/design/target-renderers.md section 16). Without --filter its tests are
those that the definition of Unreal names for that renderer, and the test that the renderer has arrived always runs with them.
For mobile the editor only shows that renderer (its Preview Rendering Level), on a device that can do more. --game starts a game instead, on a
device that is limited to ES3.1; only a test that also has the flag ClientContext runs there, and none of the editor module.
--sm5 starts the editor with Shader Model 5 (#543): its compiler makes other code of the same shader. Without --filter SM5_TESTS run.
Exit code 0 only when the log shows every matched test completed, none failed and the editor did not crash
(Tools/liberatools/ue_automation_log.py), so Select-Tests and batch runs cannot pass a crashed run.
The editor's memory is watched (Tools/liberatools/memory_watch.py): the peak and its test are printed, the curve is in
<log name>.memory.csv, and a run that brings the machine close to the end of its memory is stopped. Unless the editor itself took
that memory, the run waits for enough of it and starts once more; a second stop fails."""
import argparse
import dataclasses
import json
import sys
from collections.abc import Callable
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'Tools'))
from liberatools import crash_dialogs, engine_lock, engine_run, engine_tests, files, memory_watch, processes, quiet, test_captures, test_skips, ue_automation_log
from liberatools.engine_run import Exit

DEFAULT_ENGINE = 'C:/Program Files/Epic Games/UE_5.9' if processes.WINDOWS else None
REPOSITORY_ROOT = Path(__file__).resolve().parents[4]
EDITOR = 'Win64/UnrealEditor-Cmd.exe' if processes.WINDOWS else 'Mac/UnrealEditor-Cmd' if processes.MAC else 'Linux/UnrealEditor-Cmd'

# Every fixture argument, with its file or folder in the output of regen-fixtures.
FIXTURES = {
    'LiberaEngineTestsFixtures': '.',
    'LiberaParticleSpriteFixtures': 'particle-sprite',
    'LiberaOpaqueBatchFixture': 'rhi/OpaqueBatch.lfxp',
    'LiberaRibbonFixture': 'rhi/Ribbon.lfxp',
    'LiberaCpuParticleFixture': 'cpu/cpu-particles-render.lfxp',
    'LiberaNestedCpuFixture': 'hier-extra/nested-cpu-only-retention.lfxp',
    'LiberaDebugTextFixture': 'preview/text-preview.lfxp',   # LiveDisconnect; so one run covers it and EngineAssetPreview
    'LiberaDebugDistributionFixture': 'preview/distribution.lfxp',
    'LiberaDebuggerFixture': 'lifecycle',
    'LiberaLifecycleFixture': 'lifecycle',
    'LiberaQualityFixture': 'quality',
    'LiberaLiveFixture': 'live',
    'LiberaModelDrawFixture': 'model-draw',
    'LiberaProceduralFixtures': 'procedural',
    'LiberaParticleMaterialFixtures': 'pm',
    'LiberaInstanceGameIoFixture': 'gameio/InstanceGameIo.lfxp',
    'LiberaInstanceLimitFixture': 'gameio/InstanceLimit.lfxp',
    'LiberaSignalValueFixture': 'gameio/SignalValueGameIo.lfxp',
    'LiberaRootGameIoFixture': 'gameio/RootGameIo.lfxp',
    'LiberaGpuModelFixture': 'gpu-model.lfxp',
    'LiberaGpuParticleSortFixture': 'gpu-particle-sort.json',
    'LiberaGpuProceduralModelFixture': 'gpu-procedural-model.lfxp',
    'LiberaDrivenModelMaterialFixture': 'driven-gpu-model.lfxp',
    'LiberaDirectModelFixture': 'direct-model.lfxp',
    'LiberaDirectRibbonFixture': 'direct-ribbon.lfxp',
    'LiberaVertexAnimationFixture': 'vertex-animation.lfxp',
    'LiberaVertexAnimationGpuFixture': 'vertex-animation-gpu.lfxp',
    'LiberaCpuSpriteParityPackage': 'comparison/engine-fountain-sim-1k.lfxp',
    'LiberaMetaballFixtures': 'metaball',
    'LiberaGpuConstraintFixtures': 'gpu-constraint',
    'LiberaFluidFixtures': 'f2d',
    'LiberaFluidSamples': 'samples',
    'LiberaThreadFixture': 'batch',
    'LiberaWorldFieldFixtures': 'wf',
    'LiberaUnitsFixtures': 'units',
    'LiberaPostProcessFixtures': 'pp',
    'LiberaRenderTargetFixtures': 'rt',
    'LiberaDrawOrderFixtures': 'draw-order',
    'LiberaBoundsFixtures': 'bounds',
    'LiberaEffectNodeFixtures': 'effect-node',
    'LiberaConvertedFixtures': 'converted',
    'LiberaEmitterDeltaFixtures': 'emitter-delta',
    'LiberaGpuModulesFixtures': 'gpu-modules',
    'LiberaMovingHomeFixtures': 'moving-home',
    'LiberaSpawnTimingFixtures': 'spawn-timing',
    'LiberaFinishFixtures': 'finish',
    'LiberaFixedStepFixtures': 'fixed-step',
    'LiberaSpreadBirthsFixtures': 'spread-births',
    'LiberaParticleStayFixtures': 'particle-stay',
    'LiberaSharedChandelierFixtures': 'shared-chandelier',
    'LiberaSharedChainsFixtures': 'shared-chains',
    'LiberaEngineContentFixtures': 'engine-content',
    'LiberaReferenceFixtures': 'samples',
    'LiberaSceneDepthFixtures': 'sd',
    'LiberaTopologyFixtures': 'topo',
    'LiberaPointSetFixtures': 'point-set',
    'LiberaMorphColorFixtures': 'morph',
    'LiberaMaterialParameterFixtures': 'material-parameters',
    'LiberaVisualCheckFixtures': 'visual-check',
    # #280: tests that skipped (and so never ran) because no run passed their fixture.
    'LiberaBillboardFixture': 'billboard/moving-camera.lfxp',
    'LiberaSignalTimelineFixtures': 'timeline',
    'LiberaSpawnableFixture': 'fireworks/Fireworks.lfxp',
    'LiberaSpawnableGameIoFixture': 'adapter/GameIo.lfxp',
    'LiberaSpawnableGpuFixture': 'spawnable/spawnable.gpu.lfxp',
    'LiberaSpawnableRootGpuFixture': 'adapter/RootGpu.lfxp',
    'LiberaFluid3DSamples': 'samples',
    'LiberaSharedFixture': 'cpu/cpu-particles-render.lfxp',
}
# Files of the repository.
REPOSITORY = {
    'LiberaVertexAnimationFiles': Path(__file__).resolve().parents[4] / 'Tests/Fixtures/VertexAnimation',
}
# What --timings runs without a --filter.
TIMING_TESTS = 'Libera.Runtime.GpuPoolScope.Timings+Libera.Runtime.GpuChildren.Timings+Libera.Runtime.Benchmark.PerView+Libera.Runtime.Benchmark.MaterialParameters'
# #391: what starts the editor with another renderer than the project's. For mobile the plugin's tests switch the editor's preview
# themselves, by -LiberaRenderer (LiberaTestRendererStart.cpp): the editor refuses to start on a device below Shader Model 5.
RENDERERS = {
    'forward': ['-ini:Engine:[/Script/Engine.RendererSettings]:r.ForwardShading=1'],
    'mobile': [],
}
GAME = ['-game', '-featureleveles31']
RENDERER_IN_USE = 'Libera.Runtime.RendererInUse'
# #543: what draws GPU particles with shaders of the plugin, and the questions that every engine answers.
SM5_TESTS = ['Libera.EngineTests', 'Libera.Runtime.ParticleMaterial.RealRhi', 'Libera.Runtime.Procedural.RealRhi', 'Libera.Editor.GpuModel',
             'Libera.Editor.GpuProceduralModel', 'Libera.Editor.GpuRibbonMaterial', 'Libera.Runtime.TopologyRibbon', 'Libera.Runtime.GpuFluid']
# Where tests write, in the work folder.
OUTPUTS = {
    'LiberaEngineTestsOutput': 'engine-tests',
    'LiberaRealRenderOutput': 'rr',
    'LiberaLiveSessionRoot': 'live',
    'LiberaProceduralOutput': 'proc',
    'LiberaParticleMaterialOutput': 'pm',
    'LiberaMetaballOutput': 'metaball',
    'LiberaVisualCheckOutput': 'visual',
}


@dataclasses.dataclass
class Run:
    log: Path
    ended: Exit
    outcome: ue_automation_log.Outcome
    memory: memory_watch.MemoryWatch


def renderer_tests(renderer: str) -> list[str]:
    """The tests that the definition of Unreal names for what it says about this renderer."""
    definition = json.loads((Path(__file__).resolve().parents[4] / 'Editor/Assets/Engines/unreal.json').read_text(encoding='utf-8'))
    features = next(entry for entry in definition['renderers'] if entry['id'] == renderer).get('features', {})
    return sorted({cell['check'].partition(':')[2] for cell in features.values() if cell.get('from') == 'run'})


def editor_arguments(options: argparse.Namespace) -> list[str]:
    def values(table: dict[str, object]) -> list[str]:
        return [f'-{name}={value}' for name, value in table.items()]
    return [
        str(options.project), *(['-d3d12'] if processes.WINDOWS else []), '-unattended', '-nopause', '-nosplash',
        # -RenderOffscreen: Slate renders into offscreen textures and makes no OS windows, so a run never takes the focus or
        # the mouse from the person at the machine (Libera.Editor.Preview.* opens and raises a preview tab window). The editor
        # still renders and reads back pixels. bThrottleCPUWhenNotForeground=False: the editor is never in the foreground
        # here, so it must not slow its ticks down for that.
        '-RenderOffscreen',
        '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.EditorPerformanceSettings]:bThrottleCPUWhenNotForeground=False',
        *values({name: options.fixtures / place for name, place in FIXTURES.items()}),
        *values({'LiberaDebugFixture': options.fixtures / f'preview/{options.debug_preview}-preview.lfxp'}),
        *values({name: options.output / place for name, place in OUTPUTS.items()}),
        *values(REPOSITORY),
        # DrawOrder, RenderViews and LodViews (incl. #236 off cards, #231 GPU Stop) check real pixels on the real RHI; without
        # it they skip that part, so the runner always passes it.
        '-LiberaDrawOrderPixels',
        # The project is the dedicated verification copy, so Libera.Editor.Resources.Identity may register it or keep the
        # identity it was copied with (the adapter never decides that on its own).
        '-LiberaInitializeResourceProject',
        *values({'LiberaResourceProject': options.project, 'LiberaModelDrawVerificationProject': options.project}),
        *options.extra]


def run_editor(options: argparse.Namespace, tests: str, log: Path, more: list[str]) -> Run:
    """One editor process with the tests that match. Unreal puts the quotes back that its own parser needs around a value
    with spaces."""
    command = [str(options.engine / 'Engine/Binaries' / EDITOR), *editor_arguments(options), f'-abslog={log}', *more,
               f'-ExecCmds=Automation RunTests {tests}; Quit']
    # #279: in a full engine run the tests' read-back images go to <captures>/unreal/<test path> (LiberaTestCapture.h adds the
    # test; Benchmark tests never capture).
    captures = engine_run.capture_variable(test_captures.open_capture(options.capture_name))
    log.unlink(missing_ok=True)   # an editor that cannot start must not be judged by the log of an earlier run
    editor = engine_run.start(command, env=engine_run.environment(captures))
    memory = memory_watch.MemoryWatch(editor.pid, ue_automation_log.RunningTest(log), log.with_suffix('.memory.csv'))
    ended = engine_run.say_end(f'editor ({log.name})', engine_run.wait(editor, 0, memory))
    lines = test_skips.read_log(log) if log.is_file() else []
    return Run(log, ended, ue_automation_log.read_automation_log(lines, ended.code), memory)


def two_step_runs(options: argparse.Namespace, first: Run) -> list[Run]:
    """#280: a check that must survive an editor restart (a saved package reloads, an editor setting persists) skips in the
    main run with {two-step:write|read|write+read}. Step "write" runs those tests in a fresh editor with an empty work root,
    step "read" in another one reading what it left. Both use -UserDir under the work root, so the editor config they write is
    the work root's, never the project's."""
    waiting = [skip for skip in first.outcome.skipped if skip.condition.lower().startswith('two-step:')]
    if not waiting:
        return []
    work = engine_run.new_folder(options.output / 'two-step')
    (work / 'user').mkdir()
    runs = []
    for step in ('write', 'read'):
        tests = [skip.test for skip in waiting if step in skip.condition.partition(':')[2].split('+')]
        if not tests:
            continue
        more = [f'-LiberaTwoStepWorkRoot={work}', f'-LiberaTwoStep={step}', f"-UserDir={work / 'user'}"]
        if step == 'read':
            more += ['-LiberaGpuExpectedSizeScale=100']
        runs.append(run_editor(options, '+'.join(tests), options.output / f'ue-two-step-{step}.log', more))
    return runs


def no_graphics_run(options: argparse.Namespace, first: Run) -> list[Run]:
    """#390: a check of a server without graphics skips in the main run with {rhi:null} and runs again in an editor without a
    graphics device."""
    tests = [skip.test for skip in first.outcome.skipped if skip.condition.lower() == 'rhi:null']
    return [run_editor(options, '+'.join(tests), options.output / 'ue-no-graphics.log', ['-nullrhi'])] if tests else []


def report(run: Run, main_run: bool, options: argparse.Namespace) -> list[str]:
    """Prints what the run did and returns what is wrong with it."""
    outcome = run.outcome
    print(f"Success: {outcome.passed} of {outcome.requested if outcome.requested >= 0 else '?'} ({run.log.name})")
    print(f"Memory: the editor's peak was {run.memory.summary()} (all of it: {run.memory.curve})")
    for line in test_skips.read_log(run.log) if run.log.is_file() else []:
        if 'Result={Fail}' in line:
            print(line)
    # #280: every skip by name; a Select-Tests engine run (LIBERAFX_REQUIRE_NO_SKIPS=1) fails on one the allowlist lacks.
    # One that waits for an editor of its own is not one in the main run: that editor ran it, and its own run counts.
    skipped = [skip for skip in outcome.skipped if not (main_run and test_skips.runs_again(skip))]
    print(f'Skipped: {len(skipped)}')
    for skip in skipped:
        print(f'SKIP {skip.test} {{{skip.condition}}} {skip.reason}')
    problems = outcome.problems + [
        f'{skip.test} skipped ({{{skip.condition}}}) and Tools/test-skip-allowlist.json does not allow it.'
        for skip in test_skips.unallowed_skips('unreal', skipped)]
    crash = crash_dialogs.crash_note(run.ended.code)
    if problems and crash:
        problems.insert(0, f'the editor {crash}')
    if run.ended.why:
        problems.insert(0, f'the editor was {run.ended.why}')
    # #391: Unreal says nothing about a name that it does not find among others, for example a test without ClientContext in a game.
    if main_run and (options.renderer or options.sm5) and not options.filter.startswith('StartsWith'):
        problems += [f'no test ran for the name {name}.' for name in options.filter.split('+')
                     if not any(name.lower() in test.lower() for test in outcome.completed)]
    return [f'{problem} (log: {run.log})' for problem in problems]


def wait_for_memory(options: argparse.Namespace) -> None:
    memory_watch.wait_for_memory('unreal', memory_watch.usual_peak('unreal', options.filter))


def once_more_after_a_stop(options: argparse.Namespace, editors: Callable[[], list[Run]]) -> list[Run]:
    """An editor that is stopped because others took the machine's memory says nothing about the code: all of these editors run once more."""
    runs = editors()
    stopped = [run for run in runs if run.ended.why.startswith(memory_watch.STOPPED) and memory_watch.OWN_FAULT not in run.ended.why]
    if not stopped:
        return runs
    for run in stopped:
        kept = [file.replace(file.with_name(f'stopped-{file.name}')) for file in (run.log, run.memory.curve) if file.is_file()]
        # Not the words of a failure: the local CI looks for those.
        print(f"Memory: others had it, so the editor ended early ({run.ended.why.partition('(')[2]}. It waits for enough and runs once more. "
              f"Kept: {', '.join(map(str, kept))}", flush=True)
    wait_for_memory(options)
    return editors()


def run_all(options: argparse.Namespace) -> int:
    for place in OUTPUTS.values():
        (options.output / place).mkdir(parents=True, exist_ok=True)
    engine_tests.prepare(REPOSITORY_ROOT, options.output / OUTPUTS['LiberaEngineTestsOutput'])
    first, = once_more_after_a_stop(options, lambda: [run_editor(options, options.filter, options.log or options.output / 'ue.log', [])])
    runs = [first, *once_more_after_a_stop(options, lambda: two_step_runs(options, first)),
            *once_more_after_a_stop(options, lambda: no_graphics_run(options, first))]
    failed = [test for run in runs for test in [*run.outcome.failed, run.outcome.crash_test] if test]
    test_captures.complete_all(options.capture_name, failed)
    problems = [problem for run in runs for problem in report(run, run is first, options)]
    if 'Libera.EngineTests' in first.outcome.completed:
        problems += engine_tests.wrong_answers(REPOSITORY_ROOT, options.output / OUTPUTS['LiberaEngineTestsOutput'])
    for problem in problems:
        print(f'FAIL: {problem}')
    return 1 if problems else 0


def main() -> int:
    words = sys.argv[1:]
    cut = words.index('--') if '--' in words else len(words)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--project', type=files.full_path, required=True)
    parser.add_argument('--fixtures', type=files.full_path, required=True)
    parser.add_argument('--output', type=files.full_path, required=True)
    parser.add_argument('--engine', type=files.full_path, default=DEFAULT_ENGINE, required=DEFAULT_ENGINE is None)
    parser.add_argument('--filter', help='default: StartsWith:Libera; with --timings the timing tests')
    parser.add_argument('--log', type=files.full_path, help='default: <output>/ue.log')
    parser.add_argument('--debug-preview', choices=['engine', 'text'], default='engine')
    # #279: the folder under LIBERAFX_TEST_CAPTURES (set by Select-Tests for full engine runs) for this engine version.
    parser.add_argument('--capture-name', default='unreal')
    # #306: a Benchmark.* test run for its pass/fail only (a crash stress run): its ms are ignored, so it takes the Unreal
    # lock like any other test and does not wait for a quiet machine.
    parser.add_argument('--not-timing', action='store_true', help='a Benchmark test without the measuring lock')
    # Without it the timing tests play a few frames of every case, for their checks, and print no milliseconds.
    parser.add_argument('--timings', action='store_true', help='full timings (steady state, ms per frame), under the measuring lock')
    parser.add_argument('--renderer', choices=sorted(RENDERERS), help="another renderer than the project's, for this start")
    parser.add_argument('--game', action='store_true', help='with --renderer mobile: a game on a device of ES3.1, not the editor')
    parser.add_argument('--sm5', action='store_true', help='Shader Model 5 in place of 6')
    options = parser.parse_args(words[:cut])
    if options.game and options.renderer != 'mobile':
        parser.error('--game goes with --renderer mobile')
    if options.timings and options.not_timing:
        parser.error('--timings and --not-timing exclude each other')
    if options.renderer and options.sm5:
        parser.error('--renderer and --sm5 exclude each other')
    if options.renderer or options.sm5:
        tests = [options.filter] if options.filter else SM5_TESTS if options.sm5 else renderer_tests(options.renderer)
        options.filter = '+'.join(dict.fromkeys([RENDERER_IN_USE, *tests]))
    options.filter = options.filter or (TIMING_TESTS if options.timings else 'StartsWith:Libera')
    options.timings = options.timings or 'benchmark' in options.filter.lower() and not options.not_timing
    options.extra = [*(RENDERERS[options.renderer] + [f'-LiberaRenderer={options.renderer}', '-LiberaShaderCompileTimeout=1500'] if options.renderer else []),
                     *(['-sm5', '-LiberaShaderCompileTimeout=1500'] if options.sm5 else []), *(GAME if options.game else []), *(['-LiberaTimings'] if options.timings else []), *words[cut + 1:]]
    engine_run.open_output()
    crash_dialogs.disable_crash_dialogs()   # a crashed engine exits at once instead of waiting on the Windows crash dialog
    locks = engine_lock.EngineLocks()
    try:
        # Timings need a quiet machine (#269), so take the measuring lock first.
        if options.timings:
            locks.enter('measure', f'Unreal timings ({options.filter})')
        with locks.held('unreal', 'Unreal automation run'):
            wait_for_memory(options)
            code = run_all(options)
    except engine_lock.NotQuiet as error:
        print(error, file=sys.stderr)
        return quiet.NOT_STARTED
    except (OSError, engine_lock.LockTimeout) as error:
        print(error, file=sys.stderr)
        return 1
    finally:
        locks.exit('measure')
    return code or (quiet.DISTURBED if locks.disturbed else 0)


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
