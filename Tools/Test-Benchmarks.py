"""Checks the timing scripts (Measure-VmBaseline, Measure-ParticleCommit, Run-UnityFountainComparison) without a build and without
timings: a stand-in takes the place of every program they start. The lock folder is the test's own."""
import contextlib
import importlib.util
import io
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import mock

from liberatools import benchmarks, engine_lock, engine_run, files, paths, processes, quiet

TOOLS = Path(__file__).resolve().parent
failures = []
real_start = engine_run.start
TESTS = processes.program_name('CommentImageSmokeTests')
HOST = processes.program_name('liberafx_particle_host_benchmarks')

# Writes down each call with the locks that were held, and prints what the real benchmark programs print.
FAKE = r'''
import json, os, sys, time
from pathlib import Path
folder, words = Path(sys.argv[1]), sys.argv[2:]
locks = sorted(file.name for file in Path(os.environ['LIBERAFX_LOCK_DIR']).glob('*.lock')) if Path(os.environ['LIBERAFX_LOCK_DIR']).is_dir() else []
(folder / f'call-{time.monotonic_ns():020d}.json').write_text(json.dumps({'words': words, 'locks': locks, 'env': {k: v for k, v in os.environ.items() if k.startswith('LIBERAFX_')}}))
name = Path(words[0]).stem
text = ' '.join(words)
if (folder / 'fail').exists() and (folder / 'fail').read_text() in text:
    print('broken'); sys.exit(3)
if name == 'dotnet':
    Path(words[words.index('-o') + 1]).mkdir(parents=True, exist_ok=True)
if name == 'CommentImageSmokeTests':
    out = Path(words[2])
    out.mkdir(parents=True)
    for file in ('CpuFountain-1000.lfxp', 'CpuFountain-2000.lfxb', 'CpuMatrix-1000.lfxp'):
        (out / file).write_text('')
if name == 'liberafx_particle_host_benchmarks':
    slow = '--interpreter' in words
    print('# configuration=Release\nphase,mean_ms,p50_ms,p95_ms,max_ms')
    print('# create_all_ms=0.5,initial_spawn_all_ms=0.25,checksum=-12.5')
    print('# cpu_bytes_per_host_created=20,cpu_bytes_per_host_spawned=30')
    print('simulation_all_instances,%s,2,3,4' % (9 if slow else 1))
if name == 'liberafx_particle_phase_benchmarks':
    print('# batching=1,lanes=2,live_particles=15800\n# x=1,allocations_per_frame=0.5\nphase,mean\nadvance_wall,7.5,1')
if name == 'liberafx_math_backend_benchmarks':
    print('math,1')
'''


def check(condition, message: str) -> None:
    if not condition:
        failures.append(message)


class Bench:
    def __init__(self, folder: Path, script: str):
        self.folder, self.script, self.calls_folder = folder, script, folder / 'calls'
        self.calls_folder.mkdir(parents=True)
        self.fake = folder / 'fake.py'
        self.fake.write_text(FAKE, encoding='utf-8')

    def run(self, *arguments, repository: Path | None = None) -> tuple[int, str]:
        for file in self.calls_folder.glob('call-*'):
            file.unlink()
        spec = importlib.util.spec_from_file_location('script', TOOLS / self.script)
        module, text = importlib.util.module_from_spec(spec), io.StringIO()
        spec.loader.exec_module(module)

        def start(command: list[str], **options) -> subprocess.Popen:
            return real_start([sys.executable, str(self.fake), str(self.calls_folder), *command], **options)
        with (mock.patch.object(engine_run, 'start', start), mock.patch.object(engine_run, 'open_output', lambda: None),
              mock.patch.object(paths, 'REPOSITORY', repository or paths.REPOSITORY),
              mock.patch.dict(os.environ, {'LIBERAFX_LOCK_DIR': str(self.folder / 'locks'), 'LIBERAFX_MEASURE_PROGRAMS': 'none', 'LIBERAFX_MEASURE_SAMPLE_SECONDS': '0.1'}), mock.patch.object(sys, 'argv', [self.script, *map(str, arguments)]),
              contextlib.redirect_stdout(text), contextlib.redirect_stderr(text)):
            # The locks of the run that started this test are not this script's.
            for name in [name for name in os.environ if name.startswith('LIBERAFX_ENGINE_LOCK_OWNER_') or name == 'LIBERAFX_LOCK_WAIT_LOG']:
                del os.environ[name]
            try:
                code = module.main()
            except SystemExit as ended:
                code = ended.code
        check(not list((self.folder / 'locks').glob('*.lock')), f'{self.script} leaves a lock.')
        return code, text.getvalue()

    def calls(self, text: str) -> list[dict]:
        every = [json.loads(file.read_text(encoding='utf-8')) for file in sorted(self.calls_folder.glob('call-*.json'))]
        return [call for call in every if text in ' '.join(call['words'])]

    def fail(self, text: str) -> None:
        (self.calls_folder / 'fail').write_text(text) if text else (self.calls_folder / 'fail').unlink()


def table(file: Path) -> list[str]:
    return file.read_text(encoding='utf-8').splitlines()


def numbers(_: Path) -> None:
    text = '# a_x=1,x=2.5\n# y=3 z=4\nplain x=9\nsum,5,6\n'
    check(benchmarks.number(text, 'x') == '2.5' and benchmarks.number(text, 'z') == '4' and benchmarks.number(text, 'none') == '', 'number() reads the wrong value.')
    check(benchmarks.row(text, 'sum') == ['5', '6'], 'row() reads the wrong line.')
    try:
        benchmarks.row(text, 'su')
        failures.append('row() takes a line that is not there.')
    except engine_run.RunError:
        pass


def not_quiet(root: Path) -> None:
    """An engine outside every lock, before the measurement or beside it, shows in the exit code of each timing script."""
    engine = quiet.Stray(1, 'FakeEngine', 0, '', '')
    (root / 'template').mkdir()
    (root / 'repository').mkdir()
    git(root / 'repository', 'init', '-q')
    git(root / 'repository', 'commit', '-q', '--allow-empty', '-m', 'one')
    short = ['--counts', '1000', '--hosts', '1', '--repeats', '1']
    for script, folder, arguments, repository in (
            ('Measure-VmBaseline.py', '--output-directory', short, None),
            ('Benchmarks/Measure-ParticleCommit.py', '--work-root', ['--commit', 'HEAD', *short], root / 'repository'),
            ('Benchmarks/Run-UnityFountainComparison.py', '--work-root', ['--unity-exe', root / 'Unity.exe', '--template-project', root / 'template'], None)):
        bench = Bench(root / Path(script).stem, script)

        def timed() -> list[dict]:
            return [call for call in bench.calls('') if 'measure.lock' in call['locks']]
        for when, code, strays in (('beside', quiet.DISTURBED, lambda holders: [engine] if timed() else []), ('before', quiet.NOT_STARTED, lambda holders: [engine])):
            with mock.patch.object(quiet, 'strays', strays), mock.patch.object(engine_lock, '_sleep', lambda seconds: None), \
                    mock.patch.dict(os.environ, {'LIBERAFX_MEASURE_STRAY_MINUTES': '0'}):
                ended, text = bench.run(folder, root / f'{bench.folder.name}-{when}', *arguments, repository=repository)
            check(ended == code and 'FakeEngine' in text and bool(timed()) == (when == 'beside'), f'{script}, an engine {when} the measurement: {ended}\n{text}')


def vm_baseline(root: Path) -> None:
    bench, out = Bench(root / 'bench', 'Measure-VmBaseline.py'), root / 'out'
    code, text = bench.run('--output-directory', out, '--hosts', '1,8', '--counts', '1000', '--repeats', '2', '--lanes', '4,0', '--frames', '5', '--template-frames', '6')
    rows = table(out / 'summary.csv')
    check(code == 0 and len(rows) == 1 + 2 * 2 * 2 * 2 and rows[1] == 'CpuFountain,1000,1,auto,1,1,3,0.25,-12.5,20,30', f'VM baseline: {code}, {rows[:2]}, {len(rows)} lines\n{text}')
    check('CpuMatrix,1000,8,interpreter,2,9,3,0.25,-12.5,20,30' in rows and (out / 'CpuMatrix-1000-h8-interpreter-r2.txt').is_file(), 'VM baseline: the interpreter runs')
    check(table(out / 'template.csv')[1:] == [f'engine-fountain-template,15800,{mode},{repeat},7.5,0.5' for mode in ('lanes,4', 'lanes,0', 'interpreter,') for repeat in (1, 2)],
          f"VM baseline: {table(out / 'template.csv')}")
    check(table(out / 'math-backend.csv') == ['math,1'], 'VM baseline: the math backends')
    timed, built = bench.calls('_benchmarks'), bench.calls('cmake') + bench.calls('dotnet')
    check(timed and all(call['locks'] == ['measure.lock'] for call in timed if 'cmake' not in call['words'][0]) and not any(call['locks'] for call in built), 'VM baseline: timed under the lock, built without it')
    check(bench.calls('engine-fountain-template.lfxp')[0]['words'][-4:] == ['600', '6', '--lanes', '4'], 'VM baseline: the template arguments')
    check(bench.calls(TESTS)[0]['env']['LIBERAFX_DATA_ROOT'] == str(out / 'data'), 'VM baseline: its own data folder')
    code, text = bench.run('--output-directory', out)
    check(code == 1 and 'new output directory' in text and not bench.calls(''), 'VM baseline: an output folder that is there is refused')
    bench.fail('--interpreter')
    code, text = bench.run('--output-directory', root / 'out2', '--counts', '1000')
    check(code == 1 and 'failed (exit 3)' in text and not (root / 'out2/summary.csv').exists(), f'VM baseline: a failed run is noticed: {text}')


def git(folder: Path, *arguments: str) -> str:
    return subprocess.run(['git', '-C', str(folder), '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', *arguments], capture_output=True, text=True, check=True).stdout.strip()


def particle_commit(root: Path) -> None:
    repository, work = root / 'repository', root / 'work'
    repository.mkdir()
    git(repository, 'init', '-q')
    commits = []
    for text in ('one', 'two'):
        (repository / 'a').write_text(text)
        git(repository, 'add', '-A')
        git(repository, 'commit', '-q', '-m', text)
        commits.append(git(repository, 'rev-parse', '--short=8', 'HEAD'))
    bench = Bench(root / 'bench', 'Benchmarks/Measure-ParticleCommit.py')
    common = ['--work-root', work, '--counts', '1000,2000', '--hosts', '1', '--repeats', '2']
    code, text = bench.run('--commit', 'HEAD~1', *common, repository=repository)
    rows = table(work / commits[0] / 'summary.csv') if code == 0 else []
    check([row.rsplit(',', 4)[0] for row in rows[1:]] == [f'{commits[0]},CpuFountain,{count},1,{mode},{repeat}' for count in (1000, 2000) for repeat in (1, 2) for mode in ('auto', 'interpreter')],
          f'Particle commit: modes in turn, both package kinds: {code} {rows}\n{text}')
    check((work / 'src/a').read_text() == 'one' and any('2000.lfxb' in ' '.join(call['words']) for call in bench.calls(HOST)), 'Particle commit: the commit is checked out')
    check(all(call['locks'] == ['measure.lock'] for call in bench.calls('CpuFountain-')), 'Particle commit: timed under the lock')
    (work / 'src/a').write_text('changed')
    (work / 'src/left').write_text('')
    (work / 'src/build-bench').mkdir()
    (work / 'src/build-bench/kept').write_text('')
    code, text = bench.run('--commit', 'HEAD', *common, repository=repository)
    check(code == 0 and (work / 'src/a').read_text() == 'two' and not (work / 'src/left').exists() and (work / 'src/build-bench/kept').is_file(),
          f'Particle commit: the worktree is used again, clean, with its build: {text}')
    bench.run('--commit', 'HEAD', *common, '--skip-build', repository=repository)
    check(bench.calls(HOST) and not bench.calls('cmake') and not bench.calls('dotnet'), 'Particle commit: --skip-build builds nothing')
    code, text = bench.run('--commit', 'HEAD', *common, '--skip-build', '--kinds', 'Nothing', repository=repository)
    check(code == 1 and 'none of Nothing' in text, 'Particle commit: a run without a fixture fails')
    check(bench.run('--commit', 'nothing', *common, repository=repository)[0] == 1, 'Particle commit: an unknown commit fails')
    (root / 'other/src').mkdir(parents=True)
    (root / 'other/src/mine').write_text('')
    code, text = bench.run('--commit', 'HEAD', '--work-root', root / 'other', repository=repository)
    check(code == 1 and 'not a worktree' in text and (root / 'other/src/mine').is_file(), "Particle commit: a folder that is not its worktree stays as it is")


def unity_fountain(root: Path) -> None:
    template, work = root / 'template', root / 'work'
    for file in ('Assets/scene', 'Library/cache', 'Temp/x', 'Logs/x', 'UserSettings/x'):
        (template / file).parent.mkdir(parents=True, exist_ok=True)
        (template / file).write_text('')
    bench = Bench(root / 'bench', 'Benchmarks/Run-UnityFountainComparison.py')
    common = ['--work-root', work, '--unity-exe', root / 'Unity.exe', '--template-project', template]
    code, text = bench.run(*common)
    check(code == 0 and 'Capture exit 0' in text and 'Timing exit 0' in text, f'Unity fountain: {code}\n{text}')
    check(sorted(item.name for item in (work / 'unity').iterdir()) == ['Assets', 'Library'], "Unity fountain: the copy has no Temp, Logs and UserSettings")
    check((work / 'unity/Assets/LiberaFxBenchmarks/Editor/LiberaShurikenComparison.cs').is_file(), 'Unity fountain: the benchmark scripts are in the project')
    runs = bench.calls('-executeMethod')
    check([call['words'][-1].rsplit('.', 1)[1] for call in runs] == ['Capture', 'Timing'] and all(call['locks'] == ['measure.lock', 'unity.lock'] for call in runs), f'Unity fountain: the runs and their locks: {runs}')
    check(runs[0]['env']['LIBERAFX_COMPARISON_FIXTURES'] == str(work / 'fixtures') and runs[0]['env']['LIBERAFX_COMPARISON_OUTPUT'] == str(work / 'results'), 'Unity fountain: the folders')
    stage = bench.calls('stage-unity.py')[0]['words']
    check(stage[stage.index('--native-dll') + 1].endswith(processes.library_name('liberafx_native')), f'Unity fountain: the library: {stage}')
    bench.fail('.Timing')
    code, text = bench.run(*common, '--skip-fixtures', '--skip-stage')
    check(code == 1 and 'Timing exit 3' in text and not bench.calls('dotnet') and not bench.calls('stage-unity.py'), f'Unity fountain: a failed run counts: {code}\n{text}')
    check(bench.run(*common, '--skip-fixtures', '--skip-stage', '--mode', 'capture')[0] == 0 and len(bench.calls('-executeMethod')) == 1, 'Unity fountain: --mode capture')


def main() -> int:
    root = Path(tempfile.mkdtemp(prefix='liberafx-benchmarks-', dir=paths.scratch_root()))
    try:
        for case in (numbers, not_quiet, vm_baseline, particle_commit, unity_fountain):
            (root / case.__name__).mkdir()
            case(root / case.__name__)
    finally:
        files.remove_tree(root, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print('OK: the timing scripts, with a stand-in for every program they start.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
