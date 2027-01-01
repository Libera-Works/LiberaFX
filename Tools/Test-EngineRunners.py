"""Checks the test suite runners (.agents/skills/liberafx-local-test-suites/scripts/*.py, #315) without an engine: a small program
stands in for Godot, Unity, the Unreal editor and the .NET test program. It writes down how it was called and passes, fails,
crashes, skips or hangs as the case says."""
import contextlib
import dataclasses
import importlib.util
import io
import itertools
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from unittest import mock

from liberatools import engine_run, files, fixture_cache, memory_watch, paths, processes, unity_project

SCRIPTS = paths.REPOSITORY / '.agents/skills/liberafx-local-test-suites/scripts'
TEST_PROGRAM = processes.program_name('CommentImageSmokeTests')
GB = 1024 ** 3
ROOMY = processes.MachineMemory(96 * GB, 80 * GB, 110 * GB, 90 * GB)   # every case but those about memory: the real machine may be full
failures: list[str] = []
real_start = engine_run.start

GODOT_TESTS = paths.REPOSITORY / 'Plugins/Godot/Tests'
FAKE = r'''
import json, os, re, sys, time
from pathlib import Path
folder, words = Path(sys.argv[1]), sys.argv[2:]
call = folder / f'call-{time.monotonic_ns():020d}-{os.getpid()}.json'   # in order also when Windows sets the clock back (1.2 s, 2027-01-02)
with open(call.with_suffix('.part'), 'w', encoding='utf-8') as file:
    json.dump({'words': words, 'env': {k: v for k, v in os.environ.items() if k.upper().startswith(('LIBERAFX', 'MSBUILD'))}}, file)
call.with_suffix('.part').rename(call)   # whole or not there: a time limit may stop this program at any moment
case = next((case for case in json.loads((folder / 'cases.json').read_text()) if re.search(case['when'], ' '.join(words))), {})
log = next((words[i + 1] for i, word in enumerate(words) if word == '-logFile'), None)
log = log or next((word[8:] for word in words if word.startswith('-abslog=')), None)
out = '\n'.join(case.get('out', ['fine']))
if not case.get('silent'):
    Path(log).write_text(out) if log else print(out, flush=True)
if case.get('err'):
    print(case['err'], file=sys.stderr, flush=True)
for line in case.get('later', []):   # with pauses that the runner, which looks once a second, sees
    time.sleep(2.5)
    print(line, flush=True)
captures = os.environ.get('LIBERAFX_TEST_CAPTURE_DIR')
if captures and case.get('image'):
    (Path(captures) / 'a.png').write_text('x')
for name, text in case.get('reports', {}).items():
    Path(words[words.index('-projectPath') + 1], name).write_text(text)
first = not (mark := folder / f"once-{re.sub('[^a-z0-9]', '_', case.get('when', ''))}").exists()
mark.touch()
if case.get('leaves') and (first or not case.get('once')):
    for name in case['leaves']:
        file = Path(os.path.normpath(os.path.join(words[2], name)))
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text('half')
time.sleep(case.get('sleep', 0))
os._exit(case.get('exit', 0) if first or not case.get('once') else 0)
'''


def check(condition: bool, message: str) -> None:
    if not condition:
        failures.append(message)


def write(path: Path, text: str = '') -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    return path


def load(script: str | Path):
    file = script if isinstance(script, Path) else SCRIPTS / f'{script}.py'
    spec = importlib.util.spec_from_file_location(file.stem.replace('-', '_'), file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Bench:
    """One runner under test with its own folder, lock folder and stand-in program."""

    def __init__(self, folder: Path, script: str | Path, cases: list[dict]):
        self.folder, self.script, self.calls_folder = folder, script, folder / 'calls'
        self.calls_folder.mkdir(parents=True)
        self.play(cases)
        self.fake = write(folder / 'fake.py', FAKE)

    def play(self, cases: list[dict]) -> None:
        write(self.calls_folder / 'cases.json', json.dumps(cases))

    def run(self, *arguments, machine=lambda: ROOMY, constants={}, **variables) -> tuple[int, str]:
        module, text = load(self.script), io.StringIO()
        for name, value in constants.items():
            check(hasattr(module, name), f'{self.script}: no constant {name}')
            setattr(module, name, value)

        def start(command: list[str], **options) -> subprocess.Popen:
            return real_start([sys.executable, str(self.fake), str(self.calls_folder), *command], **options)
        settings = {'LIBERAFX_LOCK_DIR': str(self.folder / 'locks'), 'LIBERAFX_MEASURE_PROGRAMS': 'none', 'LIBERAFX_MEASURE_SAMPLE_SECONDS': '0.1',
                    'LIBERAFX_TEST_TIMINGS': str(self.folder / 'timings'),
                    'LIBERAFX_REQUIRE_NO_SKIPS': '', 'LIBERAFX_TEST_CAPTURES': '', **variables}
        with (mock.patch.object(engine_run, 'start', start), mock.patch.object(engine_run, 'open_output', lambda: None), mock.patch.object(processes, 'machine_memory', machine),
              mock.patch.dict(os.environ, settings), mock.patch.object(sys, 'argv', [str(self.script), *map(str, arguments)]),
              contextlib.redirect_stdout(text), contextlib.redirect_stderr(text)):
            # The locks of the run that started this test are not this runner's.
            for name in [name for name in os.environ if name.startswith('LIBERAFX_ENGINE_LOCK_OWNER_') or name == 'LIBERAFX_LOCK_WAIT_LOG']:
                del os.environ[name]
            code = module.main()
        return code, text.getvalue()

    def calls(self) -> list[dict]:
        return [json.loads(file.read_text(encoding='utf-8')) for file in sorted(self.calls_folder.glob('call-*.json'))]

    def call(self, text: str) -> dict:
        found = [call for call in self.calls() if text in ' '.join(call['words'])]
        check(len(found) == 1, f'{self.script}: {text} ran {len(found)} times, expected once')
        return found[0] if found else {'words': [''], 'env': {}}

    def locks_free(self) -> bool:
        return not list((self.folder / 'locks').glob('*.lock'))


def results(folder: Path, key: str) -> dict[str, dict]:
    rows = json.loads((folder / 'results.json').read_text(encoding='utf-8'))
    return {f"{row[key]} {row.get('Renderer', '')}".strip(): row for row in rows}


def expect(title: str, rows: dict[str, dict], wanted: dict[str, tuple[str, str]]) -> None:
    """wanted: test -> (result, a pattern its detail matches)."""
    check(set(rows) == set(wanted), f'{title}: the results are {sorted(rows)}')
    for name, (result, detail) in wanted.items():
        row = rows.get(name, {'Result': 'none', 'Detail': ''})
        check(row['Result'] == result and re.search(detail, row['Detail']) is not None,
              f"{title}: {name} is {row['Result']} ({row['Detail']}), expected {result} ({detail})")


# --- Godot -----------------------------------------------------------------------------------------------------------
GODOT_SMOKES = {
    'good': {'window': True, 'renderers': ['mobile', 'forward_plus'], 'd3d12': ['forward_plus'],
             'files': [{'from': 'a.lfxp', 'to': 'in/a.lfxp'}, {'from': 'set', 'to': '.', 'directory': True}],
             'env': {'LIBERAFX_X': '{fixtures}|{artifacts}'}, 'args': ['{project}']},
    'bad': {'engineErrors': [{'text': 'Parameter "x"', 'reason': 'on purpose'}]}, 'crash': {'realTime': True}, 'skipped': {}, 'wrong': {}, 'slow': {'timeoutSeconds': 1},
    'lost': {'window': True, 'd3d12': ['mobile']}, 'missing': {'files': [{'from': 'none.lfxp', 'to': 'x'}]},
    'plain': {'extension': False, 'timed': True, 'timings': True}, 'editor': {'driver': ['--drive', '{godot}']}, 'manual': {'manual': True}}


def godot_repository(root: Path) -> Path:
    folder = root / 'repo/Plugins/Godot'
    write(folder / 'Tests/smokes.json', json.dumps({'smokes': GODOT_SMOKES}))
    for name in ('Tests/project.godot', 'Tests/good.gd', 'liberafx.gdextension', 'icon.png', 'plugin.cfg', 'liberafx_player.gd', 'shaders/a.glsl'):
        write(folder / name)
    return root / 'repo'


def godot_silence(root: Path, arguments: list) -> None:
    """A smoke that printed FAIL has failed, also with exit code 0. When it then writes nothing more it is ended; one that goes on, or is only slow, is not."""
    bench = Bench(root / 'bench', 'run-godot-smokes', [
        {'when': 'bad.gd', 'out': ['ENDED child: exit -1073741819 (0xC0000005) (known, #243: x): --path x --import', 'FAIL one: two'], 'sleep': 60},
        {'when': 'crash.gd', 'out': ['ENDED child: exit -1073741819 (0xC0000005): --path x'], 'err': 'ERROR: FAIL: three', 'sleep': 60},
        {'when': 'skipped.gd', 'out': ['FAIL first'], 'later': ['ok a', 'ok b', 'ok c', 'FAIL last'], 'exit': 1},
        {'when': 'good.gd', 'out': ['FAIL one', 'the end'], 'image': True},
        {'when': 'plain.gd', 'out': ['no FAIL at the start of a line'], 'sleep': 8}])
    begin = time.monotonic()
    code, text = bench.run(*arguments[:-1], root / 'out', '--smokes', 'bad,crash,skipped,plain,good', '--renderers', 'mobile',
                           constants={'SILENCE': 5.0}, LIBERAFX_TEST_CAPTURES=str(root / 'captures'))
    silent = '^ended 5s after its last output, as it had printed FAIL; '
    check(code == 1, 'Godot: a silent smoke that failed is no pass')
    expect('Godot, silence', results(root / 'out', 'Smoke'), {
        'bad mobile': ('FAIL', silent), 'crash mobile': ('FAIL', silent), 'skipped mobile': ('FAIL', '^exit 1; '), 'plain mobile': ('PASS', '^$'),
        'good mobile': ('FAIL', '^exit 0, but it printed FAIL; ')})
    check((root / 'captures/godot/FAIL_good.mobile').is_dir(), 'Godot: the captures of a smoke with exit code 0 that printed FAIL say so')
    if processes.WINDOWS:   # #569
        check('a child crashed: exception 0xC0000005' in results(root / 'out', 'Smoke')['crash mobile']['Detail'], 'Godot: the crash of a child is named')
        check('a child' not in results(root / 'out', 'Smoke')['bad mobile']['Detail'], 'Godot: the known crash of a first import is no finding')
    check('ENDED plain.mobile: exit 0\n' in text and 'ENDED skipped.mobile: exit 1\n' in text and 'ENDED bad.mobile: exit' in text, f'Godot: every exit code is told: {text}')
    check('FAIL last' in text, f'Godot: a smoke that goes on after its first FAIL tells the rest: {text[-300:]}')
    check(time.monotonic() - begin < 50, 'Godot: the silent smokes were not waited for')


def godot_script_error(root: Path, arguments: list) -> None:
    """A script error ends a smoke's checks, and the smoke may still end with 0 at once, before the watch looks."""
    bench = Bench(root / 'bench', 'run-godot-smokes', [{'when': 'good.gd', 'err': 'SCRIPT ERROR: Invalid call.'}, {'when': '.'}])
    code, _ = bench.run(*arguments, '--output', root / 'out', '--smokes', 'good', '--renderers', 'mobile')
    check(code == 1, 'Godot: a smoke with a script error is no pass')
    expect('Godot, script error', results(root / 'out', 'Smoke'), {'good mobile': ('FAIL', '^(script error|exit 0, but a script error)')})


def godot_engine_error(root: Path, arguments: list) -> None:
    """#616: an error of Godot's own code is no pass, unless smokes.json names it for the smoke; push_error is the smoke's own matter."""
    own = 'ERROR: Parameter "x" is null.\n   at: draw (servers/rendering/a.cpp:530)\n'
    bench = Bench(root / 'bench', 'run-godot-smokes', [
        {'when': 'good.gd', 'err': own * 3}, {'when': 'bad.gd', 'err': own},
        {'when': 'plain.gd', 'err': 'ERROR: told\n   at: push_error (core/variant/variant_utility.cpp:1024)\nWARNING: old\n   at: b (scene/b.cpp:1)\n'},
        {'when': 'skipped.gd', 'err': own + 'ERROR: Condition "y"\n   at: C::~D (drivers/vulkan/c.cpp:7)\n'}, {'when': '.'}])
    code, _ = bench.run(*arguments, '--output', root / 'out', '--smokes', 'good,bad,plain,skipped', '--renderers', 'mobile')
    check(code == 1, 'Godot: a smoke with an error of the engine is no pass')
    expect('Godot, engine error', results(root / 'out', 'Smoke'), {
        'good mobile': ('FAIL', r'^exit 0, but Godot reported 1 error\(s\) .*a\.cpp'), 'bad mobile': ('PASS', '^$'), 'plain mobile': ('PASS', '^$'),
        'skipped mobile': ('FAIL', r'reported 2 error\(s\) .*c\.cpp')})


def godot(root: Path) -> None:
    repo, output, fixtures = godot_repository(root), root / 'out', root / 'fixtures'
    extension = 'liberafx_godot.dll' if processes.WINDOWS else 'libliberafx_godot.dylib' if processes.MAC else 'libliberafx_godot.so'
    os.utime(write(root / 'build/old' / extension, 'old'), (1, 1))
    write(root / 'build/new' / extension, 'new')
    write(fixtures / 'a.lfxp')
    write(fixtures / 'set/b.lfxp')
    program = write(root / 'bin' / TEST_PROGRAM)
    bench = Bench(root / 'bench', 'run-godot-smokes', [
        {'when': 'd3d12.*good.gd', 'out': ['Vulkan 1.3 - Forward+ - Using Device #0: X']},
        {'when': 'd3d12.*lost.gd', 'out': ['D3D12 12_0 - Mobile - Using Device #0: X'], 'err': 'device 0x887A0005'},
        {'when': 'bad.gd', 'exit': 4, 'out': ['the reason'], 'image': True},
        {'when': 'crash.gd', 'exit': -1073741819 if processes.WINDOWS else 3},
        {'when': 'skipped.gd', 'out': ['LIBERA-SKIP {gpu:sm5} no sm5']},
        {'when': 'wrong.gd', 'err': 'SCRIPT ERROR: parse', 'sleep': 60},
        {'when': 'slow.gd', 'sleep': 60},
        {'when': '.', 'image': True}])
    arguments = ['--godot-exe', root / 'Godot', '--build-dir', root / 'build', '--fixtures', fixtures, '--test-bin', program.parent,
                 '--repo', repo, '--output', output]
    code, text = bench.run(*arguments, LIBERAFX_REQUIRE_NO_SKIPS='1', LIBERAFX_TEST_CAPTURES=str(root / 'captures'))
    check(code == 1, 'Godot: a run with failures ends with 1')
    expect('Godot', results(output, 'Smoke'), {
        'good mobile': ('PASS', '^$'), 'good forward_plus': ('PASS', '^$'),
        'good forward_plus.d3d12': ('SKIP', '^{gpu:d3d12} .*ran with: Vulkan'),
        'bad mobile': ('FAIL', '^exit 4; .*bad.mobile.log$'), 'crash mobile': ('FAIL', '0xC0000005' if processes.WINDOWS else 'exit 3'),
        'skipped mobile': ('FAIL', 'allowlist.json does not allow it: {gpu:sm5} no sm5'),
        'wrong mobile': ('FAIL', '^script error'), 'slow mobile': ('FAIL', '^timeout after 1s'),
        'lost mobile': ('PASS', '^$'), 'lost mobile.d3d12': ('FAIL', 'device lost'), 'missing -': ('FAIL', 'fixture missing: none.lfxp'),
        'plain mobile': ('PASS', '^$'), 'editor driver': ('PASS', '^$')})
    ended = {name: row['Seconds'] for name, row in results(output, 'Smoke').items() if name in ('wrong mobile', 'slow mobile')}
    check(all(seconds < 30 for seconds in ended.values()), f'Godot: a script error and the time limit end the process: {ended}')
    godot_silence(root / 'silence', arguments)
    godot_script_error(root / 'script-error', arguments)
    godot_engine_error(root / 'engine-error', arguments)
    check('     the reason' in text and re.search(r'Godot smokes: 5 passed, 7 failed, 1 skipped', text) is not None,
          f'Godot: the output shows the end of a failed log and the counts: {text[-300:]}')
    good = bench.call('--rendering-method forward_plus --fixed-fps 60 --script res://good.gd')
    check(good['words'] == [str(root / 'Godot'), '--path', str(output / 'project'), '--rendering-method', 'forward_plus', '--fixed-fps', '60',
                            '--script', 'res://good.gd', '--', str(output / 'project')], f"Godot arguments: {good['words']}")
    check(good['env'].get('LIBERAFX_X') == f"{fixtures}|{output / 'artifacts/good'}", 'Godot: the variables are expanded')
    crash, plain, driver = bench.call('crash.gd'), bench.call('plain.gd'), bench.call('--drive')
    check('--headless' in crash['words'] and '--fixed-fps' not in crash['words'], 'Godot: headless without a window, real time when asked')
    check(str(output / 'project-plain') in plain['words'] and 'LIBERAFX_TEST_CAPTURE_DIR' not in plain['env'],
          'Godot: a timed smoke never captures, one without the extension has its own project')
    check(driver['words'] == [str(program), '--drive', str(root / 'Godot')] and 'LIBERAFX_DATA_ROOT' in driver['env'],
          f"Godot: the driver's arguments and data root: {driver['words']}")
    check((output / 'project/bin' / extension).read_text() == 'new' and (output / 'project/in/a.lfxp').is_file() and (output / 'project/b.lfxp').is_file(),
          'Godot: the newest extension and the fixtures are staged')
    captured = {folder.name for folder in (root / 'captures/godot').iterdir()}
    check('FAIL_bad.mobile' in captured and 'good.mobile' in captured and 'skipped.mobile' not in captured, f'Godot: captures {captured}')
    check(bench.locks_free(), 'Godot: the lock is free again')
    code, text = bench.run(*arguments, '--smokes', 'good, plain', '--renderers', 'mobile')
    check(code == 0 and set(results(output, 'Smoke')) == {'good mobile', 'plain mobile'}, f'Godot: named smokes and renderers only: {text[-300:]}')
    code, text = bench.run(*arguments, '--smokes', 'good', '--rendering-driver', 'd3d12')
    check(code == 0 and {name: row['Result'] for name, row in results(output, 'Smoke').items()} == {'good mobile.d3d12': 'SKIP', 'good forward_plus.d3d12': 'SKIP'},
          f'Godot: a run with Direct3D 12 only, skipped where Godot used Vulkan: {text[-300:]}')
    # Full timings only when asked for, and then under the measuring lock and without captures.
    check(all('LIBERAFX_SMOKE_TIMINGS' not in call['env'] for call in bench.calls()), 'Godot: a normal run times nothing')
    code, text = bench.run(*arguments, '--timings')
    check(code == 0 and set(results(output, 'Smoke')) == {'plain mobile'} and bench.calls()[-1]['env'].get('LIBERAFX_SMOKE_TIMINGS') == '1'
          and "'measure' taken" in text and "'godot' taken" in text and bench.locks_free(), f'Godot: --timings runs the smokes that have timings: {text[-300:]}')
    code, text = bench.run(*arguments, '--smokes', 'good', '--renderers', 'mobile', '--timings', LIBERAFX_TEST_CAPTURES=str(root / 'none'))
    check(code == 0 and set(results(output, 'Smoke')) == {'good mobile'} and 'LIBERAFX_TEST_CAPTURE_DIR' not in bench.calls()[-1]['env'],
          f'Godot: --timings with a named smoke, which captures nothing then: {text[-300:]}')
    code, text = bench.run(*arguments, '--smokes', 'goood')
    check(code == 1 and 'Not in smokes.json: goood' in text, 'Godot: an unknown smoke is refused')


# --- Unity -----------------------------------------------------------------------------------------------------------
UNITY_VERIFICATIONS = {
    'N.Good.Run': {'draws': True, 'quit': True, 'env': {'LIBERAFX_ID': '{json:a.json:list.1.id}', 'LIBERAFX_P': '{project}'}},
    'N.Second.Run': {'after': 'N.Good.Run'}, 'N.Bad.Run': {}, 'N.AfterBad.Run': {'after': 'N.Bad.Run'},
    'N.Fresh.Run': {'freshProject': True, 'projectFiles': [{'from': 'a.json', 'to': 'Assets/a.json'}]}, 'N.Skip.Run': {},
    'N.Slow.Run': {'timeoutSeconds': 5}, 'N.Compile.Run': {'timeoutSeconds': 5}, 'N.Driver.Run': {'driver': '--drive'}, 'N.Manual.Run': {'manual': True}}


def unity_files(root: Path) -> Path:
    for name, text in {'Assets/a.txt': 'a', 'Packages/manifest.json': '{"dependencies": {}}', 'Library/db': 'warm', 'capture.png': 'x',
                       'Library/Bee/1.dag': 'graph', 'Library/Bee/1.dag.json': 'graph', 'Library/Bee/artifacts/1.dag/a.dll': 'compiled',
                       'ProjectSettings/ProjectVersion.txt': 'm_EditorVersion: 7000.0.1f1\n',
                       'ProjectSettings/ProjectSettings.asset': '  m_ActiveColorSpace: 0\n'}.items():
        write(root / 'project' / name, text)
    return root / 'project'


def unity(root: Path) -> None:
    repo, project, output = root / 'repo', unity_files(root), root / 'out'
    write(repo / 'Plugins/Unity/Editor/Tests/verifications.json', json.dumps({'verifications': UNITY_VERIFICATIONS}))
    write(root / 'fixtures/a.json', '{"list": [0, {"id": "seven"}]}')
    program = write(root / 'bin' / TEST_PROGRAM)
    bench = Bench(root / 'bench', 'run-unity-verifications', [
        {'when': 'LiberaShaderWarmup', 'out': ['LIBERA-WARMUP done: 12 kernels']},
        {'when': 'N.Bad.Run', 'exit': 2, 'out': ['x', 'An Exception here'], 'image': True,
         'reports': {'bad-result.txt': 'FAIL: the sum is 3\n  at Somewhere\nerror 0.5'}},
        {'when': 'N.Good.Run', 'reports': {'good-result.txt': 'PASS 0.25'}},
        {'when': 'N.Fresh.Run', 'reports': {'fresh-result.txt': 'PASS'}},
        {'when': 'N.Skip.Run', 'out': ['LIBERA-SKIP {gpu:rt} none']},
        {'when': 'N.Slow.Run', 'sleep': 60},
        {'when': 'N.Compile.Run', 'sleep': 60, 'out': ['Compiling shader X']}])
    arguments = ['--unity-exe', root / 'Unity', '--unity-project', project, '--fixtures', root / 'fixtures', '--test-bin', program.parent,
                 '--repo', repo, '--output', output]
    write(project / 'old-result.txt', 'FAIL: of an earlier run')
    write(project / 'bad-result.txt', 'PASS')
    write(output / 'logs/Second.Run.stale-result.txt', 'of an earlier run')
    code, text = bench.run(*arguments, LIBERAFX_TEST_CAPTURES=str(root / 'captures'))
    check(code == 1, 'Unity: a run with failures ends with 1')
    check('ENDED Bad.Run: exit 2\n' in text and 'ENDED Good.Run: exit 0\n' in text, f'Unity: every exit code is told: {text}')
    expect('Unity', results(output, 'Method'), {
        '(shader warm-up)': ('PASS', '12 kernels'), 'N.Good.Run': ('PASS', '^$'), 'N.Second.Run': ('PASS', '^$'), 'N.Bad.Run': ('FAIL', '^exit 2; '),
        'N.AfterBad.Run': ('FAIL', 'needs N.Bad.Run to pass first'), 'N.Fresh.Run': ('PASS', '^$'), 'N.Skip.Run': ('SKIP', '^{gpu:rt} none$'),
        'N.Slow.Run': ('FAIL', '^timeout after 5s'), 'N.Compile.Run': ('FAIL', '^timeout while compiling shaders after 5s'), 'N.Driver.Run': ('PASS', '^$')})
    check('     N.Bad.Run: An Exception here' in text, 'Unity: the output shows why a verification failed')
    check('     N.Bad.Run: FAIL: the sum is 3\n       at Somewhere\n     error 0.5\n' in text and 'of an earlier run' not in text and 'PASS 0.25' not in text,
          f'Unity: the output has the text of the failed verification\'s result file only: {text}')
    reports = {file.name: file.read_text() for file in (output / 'logs').glob('*.txt')}
    check(reports == {'Bad.Run.bad-result.txt': 'FAIL: the sum is 3\n  at Somewhere\nerror 0.5', 'Good.Run.good-result.txt': 'PASS 0.25',
                      'Fresh.Run.fresh-result.txt': 'PASS'}, f'Unity: the result files each verification wrote are kept beside its log: {reports}')
    good, bad, fresh = bench.call('N.Good.Run'), bench.call('N.Bad.Run'), output / 'projects/Fresh.Run'
    check(good['words'][:4] == [str(root / 'Unity'), '-batchmode', '-projectPath', str(project)] and good['words'][-1] == '-quit'
          and '-enable-builtin-rp-fallback' in good['words'], f"Unity arguments: {good['words']}")
    check('-quit' not in bad['words'] and '-enable-builtin-rp-fallback' not in bad['words'], 'Unity: -quit and the built-in pipeline only where asked')
    check(good['env'].get('LIBERAFX_ID') == 'seven' and good['env'].get('LIBERAFX_P') == str(project), f"Unity: the variables: {good['env']}")
    check(str(fresh) in bench.call('N.Fresh.Run')['words'] and (fresh / 'Library/db').is_file() and (fresh / 'Assets/a.json').is_file()
          and not (fresh / 'capture.png').exists(), 'Unity: a fresh project has the project folders only')
    check((fresh / 'Library/Bee/artifacts/1.dag/a.dll').is_file() and not list((fresh / 'Library/Bee').glob('*.dag*')),
          'Unity: a fresh project has what was compiled, but not the build graph, which names the other project')
    check(bench.call('--drive')['env'].get('LIBERAFX_UNITY_EDITOR') == str(root / 'Unity'), 'Unity: the driver knows the editor')
    check((root / 'captures/unity/FAIL_Bad.Run/a.png').is_file(), 'Unity: the captures of a failed verification')
    times = json.loads((bench.folder / 'timings/unity-verifications.json').read_text())
    check('N.Bad.Run' not in times and '(shader warm-up)' not in times, f'Unity: only passed verifications are timed: {times}')
    check(bench.locks_free(), 'Unity: the lock is free again')
    # A project that came from a template, whose import logs errors.
    write(project / '.libera-template.json', json.dumps({'template': str(root / 'templates/stamp')}))
    (root / 'templates').mkdir()
    bench.play([{'when': 'LiberaShaderWarmup', 'out': ['Failed to add object of type X']}])
    code, text = bench.run(*arguments, '--methods', 'N.Second.Run')
    check(code == 0 and list(results(output, 'Method')) == ['(shader warm-up)', 'N.Good.Run', 'N.Second.Run'],
          f'Unity: the entry it runs after comes along, first: {text[-300:]}')
    check((root / 'templates/broken-stamp.txt').is_file() and not (project / 'Library').exists(),
          'Unity: a warm-up with import errors marks the template broken and drops the Library')


def unity_lost_memory(root: Path) -> None:
    """Buffers that nobody released: Unity says it at its end and passes all the same."""
    repo, project = root / 'repo', unity_files(root)
    write(repo / 'Plugins/Unity/Editor/Tests/verifications.json', json.dumps({'verifications': {'N.Good.Run': {}, 'N.Lost.Run': {}, 'N.Shared.Run': {'sharedTests': True}}}))
    bench = Bench(root / 'bench', 'run-unity-verifications', [
        {'when': 'N.Lost.Run', 'out': ['Leak Detected : Persistent allocates 80 individual allocations. To find out more ...']}, {'when': '.'}])
    code, _ = bench.run('--unity-exe', root / 'Unity', '--unity-project', project, '--fixtures', root / 'fixtures', '--repo', repo, '--output', root / 'out', '--no-warmup')
    check(code == 1, 'Unity: a verification that leaves memory behind is no pass')
    expect('Unity, memory', results(root / 'out', 'Method'), {
        'N.Good.Run': ('PASS', '^$'), 'N.Lost.Run': ('FAIL', '^exit 0, but memory was left behind: Persistent allocates 80 '),
        'N.Shared.Run': ('FAIL', '^1 wrong answer.*wrote nothing')})   # #602: the player of the shared tests ended with 0, but there is no record


def unity_shards(root: Path) -> None:
    """How the entries are split; the children themselves are the same script with one worker."""
    module = load('run-unity-verifications')
    runner = object.__new__(module.Runner)
    runner.entries = {'A': {}, 'B': {'after': 'A'}, 'C': {}, 'D': {'driver': '--x'}, 'E': {'driver': '--y'}}
    runner.wanted, runner.given, runner.options = list(runner.entries), [], mock.Mock(workers=3)
    runner.timings = object.__new__(module.Timings)
    runner.timings.seconds = {'A': 50, 'B': 5, 'C': 30}
    check(runner.shards() == [['A', 'B'], ['C'], ['D', 'E']], f'Unity: three shards are {runner.shards()}')
    runner.options.workers = 2
    check(runner.shards() == [['A', 'B'], ['C', 'D', 'E']], f'Unity: two shards are {runner.shards()}')
    runner.options.workers = 1
    check(len(runner.shards()) == 1, 'Unity: one worker needs no shards')


def unity_staging(root: Path) -> None:
    repo, project = root / 'repo', unity_files(root)
    source, target = repo / 'Plugins/Unity', project / 'Assets/LiberaFx'
    for name in ('Runtime/A.cs', 'Runtime/A.cs.meta', 'X.csproj', 'package.json', 'Tests/bin/t.dll'):
        write(source / name, name)
    for name in ('Runtime/Gone.cs', 'Runtime/Gone.cs.meta', 'Runtime.meta', 'Dead/x.cs'):
        write(target / name, 'old')
    with contextlib.redirect_stdout(io.StringIO()) as text:
        unity_project.stage_package(repo, project, write(root / 'some.lib', 'native'))
        check(not list((project / 'Assets/Plugins/x86_64').glob('*live_preview*')), 'Unity staging: a build without the live preview library')
        write(root / processes.library_name('liberafx_live_preview'), 'preview')
        unity_project.stage_package(repo, project, root / 'some.lib')
    staged = {path.relative_to(target).as_posix() for path in target.rglob('*') if path.is_file()}
    check(staged == {'Runtime/A.cs', 'Runtime/A.cs.meta', 'Runtime.meta'}, f'Unity staging: the package is {staged}')
    check(not (target / 'Dead').exists() and 'removed empty folder Dead' in text.getvalue(), 'Unity staging: an empty stale folder goes')
    manifest = json.loads((project / 'Packages/manifest.json').read_text())
    check(manifest['dependencies'].get('com.unity.splines') == '2.9.2', 'Unity staging: the packages are added')
    check('m_ActiveColorSpace: 1' in (project / 'ProjectSettings/ProjectSettings.asset').read_text(), 'Unity staging: Linear colour space')
    check(len(list((project / 'Assets/Plugins/x86_64').glob('*liberafx_native.*'))) == 1, 'Unity staging: the native library has its fixed name')
    preview = project / 'Assets/Plugins/x86_64' / processes.library_name('liberafx_live_preview')
    check(preview.read_text() == 'preview' and 'Standalone' not in Path(f'{preview}.meta').read_text(), 'Unity staging: the live preview library is for the editor only')


# --- Unreal ----------------------------------------------------------------------------------------------------------
def unreal_log(tests: dict[str, str], *more: str) -> list[str]:
    lines = [f'L: Found {len(tests)} automation tests']
    for name, result in tests.items():
        lines += [f'L: Test Started. Name={{n}} Path={{{name}}}', f'L: Test Completed. Result={{{result}}} Name={{n}} Path={{{name}}}']
    return [*lines, *more]


def unreal(root: Path) -> None:
    project, fixtures, output = write(root / 'a b/T.uproject'), root / 'fixtures', root / 'out'
    arguments = ['--project', project, '--fixtures', fixtures, '--output', output, '--engine', root / 'UE']
    bench = Bench(root / 'bench', 'run-ue-tests', [
        {'when': 'LiberaTwoStep=write', 'out': unreal_log({'Libera.A': 'Success', 'Libera.W': 'Success'})},
        {'when': 'LiberaTwoStep=read', 'out': unreal_log({'Libera.A': 'Success'})},
        {'when': 'nullrhi', 'out': unreal_log({'Libera.N': 'Success'})},
        {'when': '.', 'out': unreal_log({'Libera.A': 'Success', 'Libera.W': 'Success', 'Libera.S': 'Success', 'Libera.N': 'Success'},
                                        'L: LIBERA-SKIP [Libera.A] {two-step:write+read} later', 'L: LIBERA-SKIP [Libera.W] {two-step:write} later',
                                        'L: LIBERA-SKIP [Libera.N] {rhi:null} later',
                                        'L: LIBERA-SKIP [Libera.S] {gpu:sm6} none')}])
    code, text = bench.run(*arguments, '--', '-LiberaMore=1')
    check(code == 0 and 'Success: 4 of 4 (ue.log)' in text and 'Skipped: 1' in text and 'SKIP Libera.S {gpu:sm6} none' in text, f'Unreal: a good run passes: {text}')
    words = [call['words'] for call in bench.calls()]
    check(len(words) == 4, f'Unreal: {len(words)} editors, expected the main run, two steps and one without graphics')
    main_run = words[0]
    for word in (str(project), '-LiberaMore=1', '-RenderOffscreen', f"-LiberaRibbonFixture={fixtures / 'rhi/Ribbon.lfxp'}", f"-abslog={output / 'ue.log'}",
                 f'-LiberaResourceProject={project}', '-ExecCmds=Automation RunTests StartsWith:Libera; Quit'):
        check(word in main_run, f'Unreal: the argument {word} is missing')
    if len(words) == 4:
        check('-nullrhi' in words[3] and words[3][-1] == '-ExecCmds=Automation RunTests Libera.N; Quit' and '-nullrhi' not in words[0],
              'Unreal: the test that waits for it runs without graphics')
        check(words[1][-1] == '-ExecCmds=Automation RunTests Libera.A+Libera.W; Quit' and words[2][-1] == '-ExecCmds=Automation RunTests Libera.A; Quit'
              and (output / 'two-step/user').is_dir(), 'Unreal: the two steps run the tests that wait for them')
    code, text = bench.run(*arguments, LIBERAFX_REQUIRE_NO_SKIPS='1')
    check(code == 1 and 'FAIL: Libera.S skipped ({gpu:sm6})' in text and 'Libera.W skipped' not in text, 'Unreal: a skip outside the allowlist fails')
    bench.play([{'when': '.', 'exit': 3, 'out': unreal_log({'Libera.A': 'Fail'})}])
    code, text = bench.run(*arguments, '--filter', 'Libera.A')
    check(code == 1 and 'FAIL: Libera.A failed. (log: ' in text and 'The editor exited with code 3.' in text, f'Unreal: a failed test fails the run: {text}')
    bench.play([{'when': '.', 'out': unreal_log({'Libera.A': 'Success'})}])
    code, text = bench.run(*arguments, '--filter', 'Libera.A')
    check(code == 0, f'Unreal: one good test passes: {text}')
    check('ENDED editor (ue.log): exit 0\n' in text, f'Unreal: the exit code is told, also 0: {text}')
    # The editor is watched: the peak and its test are printed, and it is stopped before the machine is out of memory.
    started = unreal_log({'Libera.A': 'Success'}) + ['L: Test Started. Name={n} Path={Libera.Big}', '']
    bench.play([{'when': '.', 'sleep': 2.5, 'out': started}])
    code, text = bench.run(*arguments, '--filter', 'Libera.A')
    check(re.search(r"Memory: the editor's peak was \d+\.\d GB in Libera\.Big", text) is not None and 'nearly out of memory' not in text,
          f'Unreal: the peak is printed with its test: {text}')
    check('Libera.Big' in (output / 'ue.memory.csv').read_text(encoding='utf-8'), 'Unreal: the memory curve is written')
    bench.play([{'when': '.', 'sleep': 60, 'out': started}])
    low = processes.MachineMemory(96 * GB, 40 * GB, 110 * GB, 13 * GB)
    begun = time.monotonic()
    with mock.patch.object(processes, 'memory', lambda pid: 54 * GB):   # enough before the start, too little then
        code, text = bench.run(*arguments, '--filter', 'Libera.A', machine=mock.Mock(side_effect=itertools.chain([ROOMY], itertools.repeat(low))))
    check(code == 1 and 'FAIL: the editor was stopped because the machine was nearly out of memory (40.0 GB of RAM and 13.0 GB of commit free): '
          'the process held 54.0 GB in Libera.Big, far more than usual (15.0 GB)' in text and time.monotonic() - begun < 30, f'Unreal: an editor that uses up the memory is stopped: {text}')
    check('once more' not in text, f'Unreal: and does not run again, as it would do the same: {text}')
    # Others took the memory: once more when there is enough. Four editors: the main run twice, and the two steps.
    two_step = {'when': 'LiberaTwoStep=', 'out': unreal_log({'Libera.A': 'Success'})}
    good = unreal_log({'Libera.A': 'Success'}, 'L: LIBERA-SKIP [Libera.A] {two-step:write+read} later')
    # The last number stays: enough, or the two steps would be stopped too on a busy machine and wait 20 minutes for memory (#594).
    for name, seen, code_wanted, editors in (('others', [ROOMY, low, low, ROOMY], 0, 4), ('again', [ROOMY, low, ROOMY, low, ROOMY], 1, 4)):
        machine = iter(seen)
        bench.play([two_step, {'when': '.', 'sleep': 3, 'out': good}])
        before, last = len(bench.calls()), {'value': seen[-1]}

        def look() -> processes.MachineMemory:
            last['value'] = next(machine, last['value'])
            return last['value']
        with mock.patch.object(processes, 'memory', lambda pid: 3 * GB), mock.patch.object(memory_watch, '_POLL', 0.01):
            code, text = bench.run(*arguments, '--filter', 'Libera.A', machine=look)
        check(code == code_wanted and len(bench.calls()) - before == editors and text.count('runs once more') == 1 and
              ('FAIL: the editor was stopped because the machine was nearly out of memory' in text) == bool(code_wanted),
              f'Unreal: {name}: {editors} editors, exit {code_wanted}: {len(bench.calls()) - before} {code} {text}')
        check((output / 'stopped-ue.log').is_file() and (output / 'stopped-ue.memory.csv').is_file(), f'Unreal: {name}: what the stopped editor wrote is kept')
    # #391: another renderer, for one start. The test that it arrived always runs; without a filter, what the definition names does too.
    bench.play([{'when': '.', 'out': unreal_log({'Libera.Runtime.RendererInUse': 'Success', 'Libera.A': 'Success'})}])
    for renderer, setting in (('forward', '-ini:Engine:[/Script/Engine.RendererSettings]:r.ForwardShading=1'), ('mobile', '-LiberaRenderer=mobile')):
        code, text = bench.run(*arguments, '--renderer', renderer, '--filter', 'Libera.A')
        words = bench.calls()[-1]['words']
        check(code == 0 and setting in words and f'-LiberaRenderer={renderer}' in words and
              words[-1] == '-ExecCmds=Automation RunTests Libera.Runtime.RendererInUse+Libera.A; Quit', f'Unreal: {renderer} is asked for and checked: {words}')
    check('-game' not in bench.calls()[-1]['words'], 'Unreal: mobile is shown by the editor')
    bench.run(*arguments, '--renderer', 'mobile', '--game', '--filter', 'Libera.A')
    check({'-game', '-featureleveles31', '-LiberaRenderer=mobile'} <= set(bench.calls()[-1]['words']), 'Unreal: --game limits the device')
    code, text = bench.run(*arguments, '--renderer', 'mobile', '--game', '--filter', 'Libera.A+Libera.EditorOnly')
    check(code == 1 and 'no test ran for the name Libera.EditorOnly.' in text, f'Unreal: a named test that the game does not have fails the run: {text}')
    bench.run(*arguments, '--renderer', 'forward')
    check('Automation RunTests Libera.Runtime.RendererInUse' in bench.calls()[-1]['words'][-1] and 'StartsWith' not in bench.calls()[-1]['words'][-1],
          'Unreal: without a filter the definition gives the tests')
    bench.run(*arguments, '--sm5')   # #543
    words = bench.calls()[-1]['words']
    check('-sm5' in words and 'RendererInUse+Libera.EngineTests+' in words[-1], f'Unreal: --sm5 starts with Shader Model 5 and has tests of its own: {words}')
    bench.play([{'when': '.', 'silent': True}])
    code, text = bench.run(*arguments, '--filter', 'Libera.A')
    check(code == 1 and 'never started its tests' in text, f'Unreal: an editor that writes no log is not judged by the last one: {text}')
    bench.play([{'when': '.', 'out': []}])
    code, text = bench.run(*arguments, '--filter', 'Benchmark.X')
    check(code == 1 and 'never started its tests' in text, 'Unreal: a run without tests fails')
    check("'measure' taken" in text and "'unreal' taken" in text and bench.locks_free(), f'Unreal: benchmarks take the measuring lock too, and both are free again: {text}')
    code, text = bench.run(*arguments, '--filter', 'Benchmark.X', '--not-timing')
    check("'measure' taken" not in text and "'unreal' taken" in text and bench.locks_free(), f'Unreal: --not-timing leaves the measuring lock alone: {text}')
    # Full timings only when asked for, and then under the measuring lock.
    check(['-LiberaTimings' in call['words'] for call in bench.calls()[-2:]] == [True, False] and '-LiberaTimings' not in main_run,
          'Unreal: only a run for timings gets the full ones')
    code, text = bench.run(*arguments, '--timings')
    words = bench.calls()[-1]['words']
    check('-LiberaTimings' in words and 'Libera.Runtime.GpuPoolScope.Timings+' in words[-1] and "'measure' taken" in text, f'Unreal: --timings runs the timing tests: {words}')
    editors = len(bench.calls())
    try:
        bench.run(*arguments, '--timings', '--not-timing')
    except SystemExit as error:
        check(error.code == 2, f'Unreal: --timings and --not-timing exclude each other: {error.code}')
    check(len(bench.calls()) == editors, 'Unreal: no editor starts for --timings with --not-timing')


def link_folder(link: Path, target: Path) -> None:
    if processes.WINDOWS:
        import _winapi
        _winapi.CreateJunction(str(target), str(link))
    else:
        link.symlink_to(target, target_is_directory=True)


def unreal_staging(root: Path) -> None:
    repo, project = root / 'repo', write(root / 'p/T.uproject')
    source, target = repo / 'Plugins/Unreal/LiberaRuntimeForUnreal', root / 'p/Plugins/LiberaRuntimeForUnreal'
    write(source / 'LiberaRuntimeForUnreal.uplugin', 'plugin')
    write(source / 'Source/a.cpp', 'new')
    write(target / 'Binaries/keep.dll')
    write(target / 'Source/gone.cpp')
    bench = Bench(root / 'bench', 'stage-ue-plugin', [])
    code, text = bench.run('--repo', repo, '--unreal-project', project)
    staged = {path.relative_to(target).as_posix() for path in target.rglob('*') if path.is_file()}
    check(code == 0 and staged == {'LiberaRuntimeForUnreal.uplugin', 'Source/a.cpp', 'Binaries/keep.dll', '.libera-core-source-path'}, f'Unreal staging: {staged} {text}')
    check((target / '.libera-core-source-path').read_text() == str(repo / 'Core'), 'Unreal staging: the path of the sources')
    copy, times = target / 'Source/a.cpp', (source / 'Source/a.cpp').stat()
    write(copy, 'NEW')   # same size and time as the source: a second staging has no reason to touch it
    os.utime(copy, ns=(times.st_atime_ns, times.st_mtime_ns))
    write(source / 'Source/b.cpp')
    bench.run('--repo', repo, '--unreal-project', project)
    check((target / 'Source/b.cpp').is_file() and copy.read_text() == 'NEW', 'Unreal staging: an unchanged file stays as it is (incremental builds)')
    files.remove_tree(target)
    link_folder(target, source)
    try:
        code, text = bench.run('--repo', repo, '--unreal-project', project)
        check(code == 1 and 'is a link' in text and (source / 'Source/a.cpp').is_file(), 'Unreal staging: a linked plugin is refused')
    finally:
        os.rmdir(target) if processes.WINDOWS else target.unlink()


# --- .NET suites and fixtures ----------------------------------------------------------------------------------------
def dotnet(root: Path) -> None:
    program, output = write(root / 'bin' / TEST_PROGRAM), root / 'out'
    bench = Bench(root / 'bench', 'run-dotnet-suites', [{'when': '--sequence', 'exit': 5}, {'when': '--budget', 'out': ['LIBERA-SKIP {tool:dxc} none']}])
    variables = {'LIBERAFX_TEST_BIN': str(program.parent), 'LIBERAFX_PREVIEW_NATIVE_LIBRARY': 'native', 'LIBERAFX_NATIVE_TEST_LIBRARY': '',
                 'LIBERAFX_CONVERTER_EXE': 'converter', 'LIBERAFX_DOTNET_JOBS': '', 'MSBUILDDISABLENODEREUSE': '1'}
    code, text = bench.run(output, '--sequence', '--budget', '--authored-quality', '--language-startup', '--shader-sdk', '--no-such-switch', **variables)
    summary = (output / 'summary.txt').read_text().splitlines()
    check(code == 1 and sorted(summary) == ['0 --authored-quality', '0 --budget', '0 --language-startup', '0 --shader-sdk', '1 --no-such-switch', '5 --sequence'],
          f'.NET: the summary is {summary}')
    check(re.search(r'failures:\n5 --sequence\n1 --no-such-switch\n$', text) is not None and 'skipped checks: 1\nbudget LIBERA-SKIP' in text, f'.NET: the end of the output: {text}')
    calls = bench.calls()
    check(sum('--sequence' in call['words'] for call in calls) == 2 and (output / 'sequence.parallel.log').is_file(), '.NET: a suite that failed in parallel runs again alone')
    check([call['words'][2] for call in calls if '--language-startup' in call['words']] == ['ja', 'invalid', 'unsupported', 'save-failure'], '.NET: one process per startup fixture')
    check(all(call['env'].get('MSBUILDDISABLENODEREUSE') == '1' for call in calls), '.NET: a suite that builds shares no build node when the run says so')
    quality = bench.call('--authored-quality')
    check(quality['words'][2:] == [str(output / 'data/authored-quality/output')] and quality['env'].get('LIBERAFX_DATA_ROOT') == str(output / 'data/authored-quality')
          and quality['env'].get('LIBERAFX_NATIVE_TEST_LIBRARY') == 'native', f'.NET: a suite has its own folders: {quality}')
    timed = {line.split()[1] for line in (output / 'times.txt').read_text().splitlines()}
    check(timed == {'--authored-quality', '--language-startup', '--shader-sdk', '--budget', '--sequence'}, f'.NET: times.txt has {timed}')
    code, text = bench.run(output, '--budget', **variables)
    check(code == 0 and re.search(r'(?m)^failures:\s*\r?\nnone\s*$', text) is not None, f'.NET: a good run says so: {text}')
    # #649: a script whose selection came back empty played all 320 suites. Only --all does that.
    before = len(bench.calls())
    code, text = bench.run(output, **variables)
    check(code == 2 and len(bench.calls()) == before and '--all' in text and (output / 'summary.txt').read_text().split() == ['0', '--budget'],
          f'.NET: without names nothing runs, and the last results stay: {code} {text[-300:]}')
    code, text = bench.run(output, '--all', '--budget', **variables)
    check(code == 2 and len(bench.calls()) == before and 'not both' in text, f'.NET: --all beside a name is refused: {code} {text[-300:]}')
    module = load('run-dotnet-suites')
    suites = module.every_suite(module.known_switches())
    code, text = bench.run(output, '--all', **variables)
    played = {line.split()[1] for line in (output / 'summary.txt').read_text().splitlines()}
    check({*suites, '--shader-sdk'} <= played and '--all' not in played, f'.NET: --all plays every suite: {len(played)} of {len(suites) + 1}')
    check({'--budget', '--viewer-discovery', '--live-game-editor-ui', '--recovery'} <= suites and not {'--recovery-child', '--shader-sdk', '--all-documentation', '--real-rhi-fixtures', '--engine-parity'} & suites,
          '.NET: a full run has the suites, not the writers, the engine checks and the process a suite starts itself')


def fixture_writers(root: Path) -> None:
    program, output = write(root / 'bin' / TEST_PROGRAM), root / 'out'
    bench = Bench(root / 'bench', 'regen-fixtures', [{'when': '--fluid-2d-fixtures', 'exit': 9}, {'when': 'clock.lfxproj', 'sleep': 0.5},
                                                   {'when': '.', 'out': ['done', '   at System.X']}])
    write(output / 'stale.txt')
    variables = {'LIBERAFX_TEST_BIN': str(program.parent), 'LIBERAFX_DATA_ROOT': str(root / 'data')}
    code, text = bench.run(output, **variables)
    check(code == 1 and '1 step(s) failed' in text and '  - --fluid-2d-fixtures f2d (exit 9)' in text, f'Fixtures: the failed step is named: {text[-400:]}')
    check(not (output / 'stale.txt').exists() and 'at System' not in text, 'Fixtures: the folder is new, stack lines are not shown')
    check(bench.call(f"--direct-draw-fixture {output / 'direct-ribbon.lfxp'}")['words'][-1] == 'ribbon', 'Fixtures: further arguments')
    check(bench.call('--game-io')['env'].get('LIBERAFX_INSTANCE_GAMEIO_FIXTURES') == str(output / 'gameio'), 'Fixtures: the folder variables')
    module = load('regen-fixtures')
    check(set(module.FOLDER_VARIABLES) <= {switch for switch, *_ in module.WRITERS}, 'Fixtures: every test with a folder variable is run')
    calls = bench.calls()
    check(len(calls) == len(list((output / '_logs').iterdir())) > 60, 'Fixtures: a log per step')
    check(len({call['env'].get('LIBERAFX_DATA_ROOT') for call in calls}) == len(calls), 'Fixtures: a data folder of its own for every step')
    # What needs an earlier step's file or build starts after that step has ended, whatever else runs beside it.
    begins = {' '.join(json.loads(file.read_text(encoding='utf-8'))['words']): int(file.name.split('-')[1]) for file in bench.calls_folder.glob('call-*.json')}

    def begin(text: str) -> int:
        return next((time for words, time in begins.items() if text in words), 0)
    for first, second in (('clock.lfxproj', '--export '),):
        check(0 < begin(first) <= begin(second) - 5e8, f'Fixtures: {second} waits for {first}')


def fixture_second_attempt(root: Path) -> None:
    program, output = write(root / 'bin' / TEST_PROGRAM), root / 'out'
    # What a failed program leaves lies in its folder, or beside its file under the same name.
    bench = Bench(root / 'bench', 'regen-fixtures', [
        {'when': '--fluid-2d-fixtures', 'exit': 9, 'once': True, 'leaves': ['deep/half.lfxp']},
        {'when': '--gpu-model-fixture', 'exit': -1073741819, 'once': True, 'leaves': ['../gpu-model.half.json']},
        {'when': '--bounds-fixtures', 'exit': 3, 'leaves': ['kept.txt']},
        {'when': 'clock.lfxproj', 'exit': 1, 'once': True},
        {'when': 'shaders .*good', 'exit': 1, 'once': True}])
    code, text = bench.run(output, LIBERAFX_TEST_BIN=str(program.parent), LIBERAFX_DATA_ROOT=str(root / 'data'))
    ran = [' '.join(call['words']) for call in bench.calls()]

    def times(part: str) -> int:
        return sum(part in words for words in ran)
    told = [line for line in text.splitlines() if line.startswith(fixture_cache.SECOND_ATTEMPT)]
    check(len(told) == 2 and any('--fluid-2d-fixtures f2d (exit 9 at the first; log: ' in line for line in told) and any('--gpu-model-fixture' in line for line in told),
          f'Fixtures: a pass at the second attempt is told: {told}')
    check(times('--fluid-2d-fixtures') == 2 and not (output / 'f2d').exists(), 'Fixtures: the folder of the failed attempt is gone before the second')
    check(times('--gpu-model-fixture') == 2 and not (output / 'gpu-model.half.json').exists(), 'Fixtures: so is a file beside the output')
    check(times('--bounds-fixtures') == 2 and code == 1 and '--bounds-fixtures bounds (exit 3)' in text, f'Fixtures: a step that fails twice has failed: {text[-600:]}')
    check(times('clock.lfxproj') == 1 and '  - converter: clock (exit 1)' in text, 'Fixtures: no second attempt for a step that builds')
    good = [words for words in ran if re.search(r'shaders .*project-shader[\\/]good', words)]   # one for each engine
    check(good and len(good) == len(set(good)) and re.search(r'interpreter \(good[^)]*\) \(exit 1\)', text), f'Fixtures: none for a step that writes beside its input: {good}')
    check('3 step(s) failed' in text, f'Fixtures: the failed steps: {text[-600:]}')
    # A timeout, with a writer that has 1 s.
    module = load('regen-fixtures')
    folder, data = root / 'slow', root / 'slow-data'
    (folder / '_logs').mkdir(parents=True)
    data.mkdir()
    steps = module.Steps(folder, data)
    steps.add(module.Step('slow', [sys.executable, '-c', 'import time; time.sleep(60)'], 1, writes=folder / 'slow'))
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
        steps.run(1)
    check(steps.failed == ['slow (timeout after 1s)'] and len(list((folder / '_logs').iterdir())) == 1, f'Fixtures: no second attempt after a timeout: {steps.failed}')


def gpu_canonical(root: Path) -> None:
    godot, output = write(root / 'godot.exe'), root / 'out'
    bench = Bench(root / 'bench', GODOT_TESTS / 'RunGpuCanonical.py', [{'when': 'gpu_canonical.gd', 'out': ['compared']}])
    arguments = ('--artifact-directory', output, '--godot-executable', godot)
    code, text = bench.run(*arguments)
    project = output / 'managed/Converter/Gpu.Tests/LiberaFx.Converter.Gpu.Tests.csproj'
    check(code == 0 and bench.locks_free(), f'GPU canonical: {code} {text}')
    check(str(paths.REPOSITORY / 'Tools/Packaging/Native/LiberaFxNative.targets') in project.read_text(encoding='utf-8-sig') and (output / 'managed/Converter/Gpu').is_dir()
          and not [file for file in (output / 'managed').rglob('*') if {'bin', 'obj'} & set(file.parts)], 'GPU canonical: the copied test project')
    # The copy is built only in the engine run. What a project of the copy names must be in the copy (#325: Converter/Gpu got a reference that was not).
    copied = list((output / 'managed').rglob('*.csproj'))
    named = [(file.name, reference, (file.parent / reference.replace('\\', '/')).resolve()) for file in copied
             for references in re.findall(r'<(?:ProjectReference Include|Import Project|None Include)="([^"]+)"', file.read_text(encoding='utf-8-sig'))
             for reference in references.split(';')]
    check(len(copied) >= 2 and len(named) >= 2 and not [(name, reference) for name, reference, there in named if not there.is_file()],
          f"GPU canonical: a project of the copy names a file that is not there: {[(name, reference) for name, reference, there in named if not there.is_file()]}")
    exported, compared = bench.call('--export'), bench.call('gpu_canonical.gd')
    check(exported['words'] == ['dotnet', 'run', '-c', 'Release', '--project', str(project), '--', '--export', str(output / 'godot-project')]
          and exported['env']['LIBERAFX_DATA_ROOT'] == str(output / 'user-data/liberafx'), f'GPU canonical: the export {exported}')
    check(compared['words'][0] == str(godot) and compared['words'][compared['words'].index('--path') + 1] == str(output / 'godot-project'), f'GPU canonical: the comparison {compared}')
    check({'gpu_canonical.gd', 'LiberaGpuParticle.cpp', 'project.godot'} <= {file.name for file in (output / 'godot-project').iterdir()}, "GPU canonical: the Godot project's files")
    private = load(GODOT_TESTS / 'RunGpuCanonical.py').private_variables(root / 'data')
    check(private['DOTNET_ADD_GLOBAL_TOOLS_TO_PATH'] == 'false' and private['DOTNET_CLI_HOME'] == str(root / 'data/dotnet'), "GPU canonical: .NET must not add its folder to the user's PATH")
    check('LIBERAFX_ENGINE_LOCK_OWNER_GODOT' in compared['env'] and 'LIBERAFX_ENGINE_LOCK_OWNER_GODOT' not in exported['env'], 'GPU canonical: Godot runs under its lock, the build does not')
    checkout = root / 'checkout'
    for name in ('Converter/Gpu/a.cs', 'Converter/Gpu/b.hlsl', 'Converter/Gpu/notes.txt', 'Converter/Gpu/bin/c.cs', 'Converter/Gpu.Tests/obj/d.cs', 'SDK/Far/e.cs', 'SDK/Other/f.cs'):
        write(checkout / name)
    reference = '<Project><ItemGroup><ProjectReference Include="{}" /></ItemGroup></Project>'.format
    write(checkout / 'Converter/Gpu.Tests/LiberaFx.Converter.Gpu.Tests.csproj',
          r'<Project><Import Project="..\..\Tools\Packaging\Native\LiberaFxNative.targets" /><ItemGroup><ProjectReference Include="..\Gpu\Gpu.csproj" /></ItemGroup></Project>')
    write(checkout / 'Converter/Gpu/Gpu.csproj', reference(r'..\..\SDK\Far\Far.csproj'))
    write(checkout / 'SDK/Far/Far.csproj', reference(r'..\..\Converter\Gpu\Gpu.csproj'))
    load(GODOT_TESTS / 'RunGpuCanonical.py').copy_sources(root / 'checkout', root / 'copy')
    check(sorted(file.relative_to(root / 'copy').as_posix() for file in (root / 'copy').rglob('*') if file.is_file())
          == ['Converter/Gpu.Tests/LiberaFx.Converter.Gpu.Tests.csproj', 'Converter/Gpu/Gpu.csproj', 'Converter/Gpu/a.cs', 'Converter/Gpu/b.hlsl', 'SDK/Far/Far.csproj', 'SDK/Far/e.cs'],
          'GPU canonical: only sources of the referenced projects are copied, no bin and obj')
    write(output / 'stale')
    for failing in ('--export', 'gpu_canonical.gd'):
        bench.play([{'when': failing, 'exit': 7}])
        code, text = bench.run(*arguments)
        check(code == 1 and 'failed (exit 7)' in text and not (output / 'stale').exists() and bench.locks_free(), f'GPU canonical: {failing} fails: {code} {text}')
    write(root / 'mine/file')
    code, text = bench.run('--artifact-directory', root / 'mine', '--godot-executable', godot)
    check(code == 1 and 'not from this script' in text and (root / 'mine/file').is_file(), f'GPU canonical: a foreign folder stays: {text}')
    check(bench.run('--artifact-directory', root / 'new', '--godot-executable', root / 'none')[0] == 1 and not (root / 'new').exists(), 'GPU canonical: no Godot')
    alone = Bench(root / 'alone', GODOT_TESTS / 'RunGpuCanonical.py', [])
    code, text = alone.run('--artifact-directory', root / 'export', '--export-only')
    check(code == 0 and [call['words'][0] for call in alone.calls()] == ['dotnet'] and 'engine lock' not in text.lower(), f'GPU canonical: the export alone starts no Godot and takes no lock: {code} {text} {alone.calls()}')
    # #430: a finished library is used, by the build and by the program; without one, the checkout's own is built.
    check('LIBERAFXNATIVE' not in map(str.upper, alone.call('--export')['env']), f"GPU canonical: a library that nobody named: {alone.call('--export')}")
    made = Bench(root / 'made', GODOT_TESTS / 'RunGpuCanonical.py', [])
    code, text = made.run('--artifact-directory', root / 'export', '--export-only', '--native', root / 'made.dll')
    given = {name.upper(): value for name, value in made.call('--export')['env'].items()}   # Windows writes them so
    check(code == 0 and given.get('LIBERAFXNATIVE') == given.get('LIBERAFX_NATIVE_TEST_LIBRARY') == str(root / 'made.dll'), f'GPU canonical: the finished library: {code} {text} {given}')
    alone.play([{'when': '--export', 'exit': 7}])
    check(alone.run('--artifact-directory', root / 'export', '--export-only')[0] == 1, 'GPU canonical: the export alone tells its failure')


def memory_numbers(root: Path) -> None:
    machine, block = processes.machine_memory(), bytearray(os.urandom(1) * (64 * 1024 * 1024))
    check(0 < machine.free_ram <= machine.ram and 0 < machine.free_commit <= machine.commit, f'Memory: the numbers of the machine are {machine}')
    own = processes.memory(os.getpid())
    check(len(block) <= own < machine.ram, f'Memory: this process holds {own} bytes, at least {len(block)} expected')
    gone = subprocess.Popen([sys.executable, '-c', ''])
    gone.wait()
    check(processes.memory(gone.pid) == 0, 'Memory: a process that is gone holds nothing')
    check(memory_watch.low_limit(96 * GB, 6, 16) == 6 * GB and memory_watch.low_limit(16 * GB, 6, 16) == GB, 'Memory: a small machine has a lower limit')


def waits_for_memory(root: Path) -> None:
    """Every runner looks before it starts an engine, once in a run."""
    low, crowd = processes.MachineMemory(96 * GB, 40 * GB, 110 * GB, 13 * GB), {1: 'dotnet.exe', 2: 'dotnet.exe', 3: 'a', 4: 'b', 5: 'c', 6: 'd', 7: 'e'}
    sizes = {1: 9 * GB, 2: 8 * GB, 3: 7 * GB, 4: 6 * GB, 5: 5 * GB, 6: 4 * GB, 7: 3 * GB}

    def look(engine: str, *seen, seconds: str = '') -> tuple[str, int]:
        machine, text = mock.Mock(side_effect=itertools.chain(seen, itertools.repeat(seen[-1]))), io.StringIO()
        with (mock.patch.object(processes, 'machine_memory', machine), mock.patch.object(processes, 'names', lambda: crowd), mock.patch.object(processes, 'memory', sizes.get),
              mock.patch.object(memory_watch, '_POLL', 0.01), mock.patch.dict(os.environ, {memory_watch.LONGEST_WAIT: seconds}), contextlib.redirect_stdout(text)):
            memory_watch.wait_for_memory(engine)
        return text.getvalue(), machine.call_count
    check(look('unreal', ROOMY) == ('', 1), f"Memory: with enough there is nothing to say: {look('unreal', ROOMY)}")
    text, count = look('unreal', low, low, ROOMY)
    check(count == 3 and len(text.splitlines()) == 2 and '40.0 GB of RAM and 13.0 GB of commit are free, it needs 21.0 GB and 28.8 GB' in text and 'enough for unreal after' in text
          and 'held by dotnet.exe 17.0 GB in 2 processes, a 7.0 GB, b 6.0 GB, c 5.0 GB, d 4.0 GB.' in text, f'Memory: it waits, says why once, and goes on: {text}')
    text, _ = look('godot', low, seconds='0.1')
    check('still too little for godot' in text and 'look at the memory of the machine first, not at the test' in text, f'Memory: the longest wait ends: {text}')
    check(look('unity', low, seconds='0') == ('', 0), 'Memory: 0 seconds turn it off')
    some = dataclasses.replace(ROOMY, free_commit=20 * GB)   # enough for Godot, too little for Unreal
    check(look('godot', some)[0] == '' and 'waits' in look('unreal', some, ROOMY)[0], 'Memory: each engine has its own size')
    peaks = {tests: memory_watch.usual_peak('unreal', tests) for tests in ('StartsWith:Libera', 'Libera.A', 'Libera.A+Libera.B+Libera.C', '+'.join(['Libera.A'] * 40))}
    check(list(peaks.values()) == [15, 9, 10, 15], f'Memory: a run of a few tests needs less than the whole suite: {peaks}')
    with tempfile.TemporaryDirectory(dir=root) as folder, mock.patch.dict(os.environ, {'LIBERAFX_LOCK_WAIT_LOG': str(Path(folder, 'waits'))}):
        look('godot', low, seconds='0.1')
        look('godot', low, ROOMY)
        look('godot', ROOMY)
        waits = [json.loads(line) for line in Path(folder, 'waits').read_text().splitlines()]
    check([wait['engine'] for wait in waits] == ['memory'] * 2 and waits[0]['waitSeconds'] >= 0.1, f'Memory: a wait is told apart from the test time: {waits}')
    small = processes.MachineMemory(16 * GB, 6 * GB, 24 * GB, 10 * GB)
    check(look('unreal', small)[0] == '', f"Memory: a small machine does not wait for what it never has: {look('unreal', small, ROOMY)[0]}")
    for script, engine in (('run-ue-tests', 'unreal'), ('run-godot-smokes', 'godot'), ('run-unity-verifications', 'unity'), (GODOT_TESTS / 'RunGpuCanonical.py', 'godot')):
        source = (script if isinstance(script, Path) else SCRIPTS / f'{script}.py').read_text(encoding='utf-8')
        check(source.count(f"memory_watch.wait_for_memory('{engine}'") == 1, f'Memory: {script} looks before it starts {engine}')


def left_over(folder: Path) -> None:
    """A test that ends by itself, with a failure or a crash, leaves nothing running that it had started."""
    if not processes.WINDOWS:
        return
    sleeper = ("import os,subprocess,sys,time;g=subprocess.Popen([sys.executable,'-c','import time;time.sleep(60)']);"
               "open(sys.argv[1]+'.part','w').write(f'{os.getpid()} {g.pid}');os.rename(sys.argv[1]+'.part',sys.argv[1]);time.sleep(60)")
    program = ("import os,subprocess,sys,time\nsubprocess.Popen([sys.executable,'-c',sys.argv[1],sys.argv[2]])\n"
               "while not os.path.exists(sys.argv[2]): time.sleep(.05)\nos.abort() if sys.argv[3]=='crash' else sys.exit(int(sys.argv[3]))")
    for how in ('1', 'crash', '0'):
        ids, said = folder / f'ids-{how}', io.StringIO()
        with mock.patch.object(engine_run, 'LEFT_OVER_SECONDS', 0.5), contextlib.redirect_stdout(said):
            process = real_start([sys.executable, '-c', program, sleeper, str(ids), how], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            ended = engine_run.wait(process, 60)
        pids = [int(word) for word in ids.read_text().split()]
        check(not ended.why and (ended.code == 0) == (how == '0'), f'Left over: the end itself is not changed: {how}, {ended}')
        check(all([processes.wait_gone(pid, 5) for pid in pids]), f'Left over: what a test had started ends with it ({how}): {pids}')
        check('LEFT OVER, stopped' in said.getvalue(), f'Left over: the log names it ({how}): {said.getvalue()}')


def scripts_of_smokes(_: Path) -> None:
    """A smoke that is taken out must not take a file with it that another smoke still extends, loads or copies (#602)."""
    there = {file.name for file in [*GODOT_TESTS.rglob('*.gd'), *GODOT_TESTS.parent.glob('*.gd')]}
    missing = [f'{file.name} names {name}' for file in GODOT_TESTS.glob('*.gd')
               for name in re.findall(r'(?:^extends |\b(?:pre)?load\()"res://(\w+\.gd)"', file.read_text(encoding='utf-8-sig'), re.MULTILINE) if name not in there | {'node.gd'}]   # globals_picker_editor.gd writes that one itself
    smokes = json.loads((GODOT_TESTS / 'smokes.json').read_text(encoding='utf-8-sig'))['smokes']
    missing += [f"{name} copies {file['from']}" for name, entry in smokes.items() for file in entry.get('repoFiles', []) if not (paths.REPOSITORY / file['from']).exists()]
    check(bool(there) and not missing, f'Godot: files that smokes need are not there: {missing}')


def renderers_of_unreal(_: Path) -> None:
    """The definition names the shared tests by their own names; Unreal plays them all in one test."""
    names = load(SCRIPTS / 'run-ue-tests.py').renderer_tests('forward')
    check('Libera.EngineTests' in names and all(name.startswith('Libera.') for name in names), f'Unreal: the tests of a renderer are {names}')


def main() -> int:
    root = Path(tempfile.mkdtemp(prefix='liberafx-runners-', dir=paths.scratch_root()))
    try:
        for case in (memory_numbers, waits_for_memory, left_over, godot, unity, unity_lost_memory, unity_shards, unity_staging, unreal, unreal_staging, dotnet, fixture_writers, fixture_second_attempt, gpu_canonical, scripts_of_smokes, renderers_of_unreal):
            (root / case.__name__).mkdir()
            case(root / case.__name__)
    finally:
        files.remove_tree(root, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print('OK: the runners of the engine, .NET and fixture suites, with a stand-in for every program they start.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
