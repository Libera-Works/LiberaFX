"""Engine comparison (#144): a Unity Particle System (Shuriken) fountain against the LIBERA FX Fountain sample.

  python Tools/Benchmarks/Run-UnityFountainComparison.py --work-root G:/libera_agent_test_work_space/p144c
      --unity-exe "C:/Program Files/Unity/Hub/Editor/6000.3.30f1/Editor/Unity.exe" --template-project <prepared URP project>

1. Writes the fixtures (the test program's --engine-comparison-fixtures): the sample package, its simulation variants and
   engine-fountain-spec.json, the values the Shuriken fountain is built from.
2. Copies a prepared Unity project (Library included, so nothing is imported again) to <work root>/unity, stages the LIBERA FX
   package and the native library (stage-unity.py), and adds Tools/Benchmarks/Unity as Assets/LiberaFxBenchmarks.
3. Runs LiberaFx.Benchmarks.Editor.LiberaShurikenComparison.Capture and/or .Timing in batch mode. Results in <work root>/results:
   unity-fountain-comparison.csv, unity-fountain-notes.txt, unity-fountain-frame180.png.

Takes the locks 'measure' and 'unity' for step 3 (#269). The timing runs in the Editor's Play Mode (a Development-like
configuration): see docs/design/vm-typed-values.md, "Engine comparison". Exits with the number of failed runs.
Exit code 75: nothing measured, an engine ran outside every lock; 76: one ran beside the measurement, measure again."""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from liberatools import benchmarks, engine_lock, engine_run, files, paths, processes

METHODS = {'capture': ['Capture'], 'timing': ['Timing'], 'both': ['Capture', 'Timing']}


def write_fixtures(work: Path, fixtures: Path) -> None:
    files.remove_tree(fixtures)
    tests = benchmarks.build_tests(paths.REPOSITORY, work / 'tests-bin', work / 'dotnet-build.log')
    benchmarks.run('The fixture writer', [tests, '--engine-comparison-fixtures', fixtures], work / 'fixtures.log', {'LIBERAFX_DATA_ROOT': str(work / 'data')})


def stage(options: argparse.Namespace, project: Path) -> None:
    if not project.exists():
        files.copy_tree(options.template_project, project, skip=('Temp', 'Logs', 'UserSettings'))
    script = paths.REPOSITORY / '.agents/skills/liberafx-local-test-suites/scripts/stage-unity.py'
    print(benchmarks.run('stage-unity.py', [sys.executable, script, '--repo', paths.REPOSITORY, '--unity-project', project, '--native-dll', options.native_dll],
                         options.work_root / 'stage-unity.log'), end='')
    files.sync_tree(HERE / 'Unity', project / 'Assets/LiberaFxBenchmarks', skip_files=('*.meta',), purge=True)


def compare(options: argparse.Namespace, locks: engine_lock.EngineLocks) -> int:
    work = options.work_root
    fixtures, results, project = work / 'fixtures', work / 'results', work / 'unity'
    results.mkdir(parents=True, exist_ok=True)
    if not options.skip_fixtures:
        write_fixtures(work, fixtures)
    if not options.skip_stage:
        stage(options, project)
    variables = {'LIBERAFX_COMPARISON_FIXTURES': str(fixtures), 'LIBERAFX_COMPARISON_OUTPUT': str(results)}
    failed = 0
    with locks.held('measure', 'Unity fountain comparison (timings)'), locks.held('unity', 'Unity fountain comparison'):
        for method in METHODS[options.mode]:
            log = results / f'unity-{method.lower()}.log'
            # A graphics device is needed for both: Shuriken's simulation and the LIBERA FX draw path run as in a game.
            graphics = ['-force-d3d11'] if processes.WINDOWS else []
            ended = engine_run.wait(engine_run.start([str(options.unity_exe), '-batchmode', '-projectPath', str(project), *graphics, '-logFile', str(log), '-executeMethod',
                                                      f'LiberaFx.Benchmarks.Editor.LiberaShurikenComparison.{method}'], env=engine_run.environment(variables)), 0)
            print(f'{method} {ended.text()} (log {log})')
            failed += not ended.passed
    return failed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--work-root', type=files.full_path, required=True)
    parser.add_argument('--unity-exe', type=files.full_path, required=True)
    parser.add_argument('--template-project', type=files.full_path, required=True, help='copied when <work root>/unity is not there yet')
    parser.add_argument('--native-dll', type=files.full_path, default=paths.REPOSITORY / 'Runtime/build-native/Release' / processes.library_name('liberafx_native'))
    parser.add_argument('--mode', choices=METHODS, default='both')
    parser.add_argument('--skip-fixtures', action='store_true')
    parser.add_argument('--skip-stage', action='store_true')
    options = parser.parse_args()
    return benchmarks.measure(lambda locks: compare(options, locks))


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
