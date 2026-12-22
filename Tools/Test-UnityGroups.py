"""Checks how Unity verifications share an editor (Tools/liberatools/unity_groups.py and run-unity-verifications.py), without Unity: a
stand-in plays the editor, with members that leave a state behind, crash, hang or do not end. And, in the sources, that every entry
marked "group" in verifications.json may share an editor.

  python Tools/Test-UnityGroups.py"""
import collections
import contextlib
import importlib.util
import io
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest import mock

from liberatools import engine_run, files, memory_watch, paths, test_names, unity_groups

RUNNER = paths.REPOSITORY / '.agents/skills/liberafx-local-test-suites/scripts/run-unity-verifications.py'
MANIFEST = paths.REPOSITORY / 'Plugins/Unity/Editor/Tests/verifications.json'
failures: list[str] = []
real_start = engine_run.start
# The editor: "state" lives as long as this process, as the statics of a Unity editor do.
EDITOR = r'''
import json, os, sys, time
from pathlib import Path
words, state = sys.argv[1:], set()
log = open(words[words.index('-logFile') + 1], 'w', encoding='utf-8')
project = Path(words[words.index('-projectPath') + 1])
def play(method, variables):
    print('body of', method, variables.get('LIBERAFX_NAME'), file=log, flush=True)
    (project / 'result.txt').write_text('numbers of ' + method)
    if 'Leaks' in method: state.add('left behind')
    if 'Victim' in method and state: print('Exception: found what was', *state, file=log, flush=True); return 1, ''
    if 'Needs' in method and not state: print('Exception: needs a state', file=log, flush=True); return 1, ''
    if 'Broken' in method: return 1, ''
    if 'Skips' in method: print('LIBERA-SKIP {gpu:rt} none', file=log, flush=True)
    if 'Crashes' in method: log.close(); os._exit(5)
    if 'Cuts' in method and 'RunGroup' in ' '.join(words): raise EOFError
    if 'Hangs' in method: time.sleep(60)
    if 'NoEnd' in method and 'RunGroup' in ' '.join(words): return 1, 'returned without LiberaVerification.End'
    if 'Slows' in method and 'RunGroup' in ' '.join(words): return 1, 'left Time.captureDeltaTime at 0.0167 (it was 0)'
    return 0, ''
method = words[words.index('-executeMethod') + 1]
if method.endswith('RunGroup'):
    group = json.loads(Path(os.environ['LIBERAFX_VERIFICATION_GROUP']).read_text(encoding='utf-8'))
    print('start of the editor', file=log, flush=True)
    for member in group['members']:
        def tell(**row):
            with open(group['report'], 'a', encoding='utf-8') as file: file.write(json.dumps({'method': member['method'], **row}) + '\n')
        print('LIBERA-VERIFICATION begin', member['method'], file=log, flush=True)
        tell(code=0, why='begin', seconds=0, reports=[])
        try:
            code, why = play(member['method'], {one['name']: one['value'] for one in member['variables']})
        except EOFError:   # the editor ends while it writes the line, or the line is broken and the editor goes on
            whole = json.dumps({'method': member['method'], 'code': 0, 'why': '\u3042'}, ensure_ascii=False).encode()
            with open(group['report'], 'ab') as file: file.write(whole[:-3] + (b'\n' if 'Goes' in member['method'] else b''))
            if 'Goes' in member['method']: continue
            log.close(); os._exit(0 if 'Quiet' in member['method'] else 5)
        copy = Path(member['logs'] + 'result.txt'); copy.write_text((project / 'result.txt').read_text())
        tell(code=code, why=why, seconds=1.2, reports=[str(copy)])
    log.close(); os._exit(0)
code = play(method, os.environ)[0]
log.close(); os._exit(code)
'''


def check(condition: object, message: str) -> None:
    if not condition:
        failures.append(message)


class Bench:
    """Only the member that hangs has a short time limit: alone, the limit counts the start of the stand-in too, and that takes seconds on a busy
    machine."""
    def __init__(self, folder: Path, *names: str, **entries: dict):
        self.folder, self.output, self.starts = folder, folder / 'out', []
        for path, text in {'project/ProjectSettings/ProjectVersion.txt': 'm_EditorVersion: 6000.3.1f1\n', 'project/Assets/a.txt': 'a', 'editor.py': EDITOR, 'fixtures/a': 'a',
                           'repo/Plugins/Unity/Editor/Tests/verifications.json': json.dumps({'verifications': {
                               f'N.{name}.Run': {'group': True, 'draws': True, 'timeoutSeconds': 2 if name == 'Hangs' else 600, 'env': {'LIBERAFX_NAME': name}} | entries.get(name, {}) for name in names}})}.items():
            (folder / path).parent.mkdir(parents=True, exist_ok=True)
            (folder / path).write_text(text, encoding='utf-8')
        spec = importlib.util.spec_from_file_location('run_unity_verifications', RUNNER)
        self.module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.module)

    def run(self, *arguments: str, **variables: str) -> tuple[int, dict[str, dict], str]:
        text = io.StringIO()
        self.starts.clear()

        def start(command: list[str], **options) -> subprocess.Popen:
            self.starts.append(command[command.index('-executeMethod') + 1])
            return real_start([sys.executable, str(self.folder / 'editor.py'), *command], **options)
        words = [str(RUNNER), '--unity-exe', self.folder / 'Unity', '--unity-project', self.folder / 'project', '--fixtures', self.folder / 'fixtures',
                 '--output', self.output, '--repo', self.folder / 'repo', '--no-warmup', *arguments]
        settings = {'LIBERAFX_LOCK_DIR': str(self.folder / 'locks'), 'LIBERAFX_TEST_TIMINGS': str(self.folder / 'timings'), 'LIBERAFX_REQUIRE_NO_SKIPS': '',
                    'LIBERAFX_TEST_CAPTURES': '', 'LIBERAFX_UNITY_WORKERS': '', memory_watch.LONGEST_WAIT: '0', unity_groups.SWITCH: '', **variables}
        with (mock.patch.object(engine_run, 'start', start), mock.patch.object(engine_run, 'open_output', lambda: None), mock.patch.dict(os.environ, settings),
              mock.patch.object(sys, 'argv', list(map(str, words))), contextlib.redirect_stdout(text), contextlib.redirect_stderr(text)):
            for name in [name for name in os.environ if name.startswith('LIBERAFX_ENGINE_LOCK_OWNER_') or name == 'LIBERAFX_LOCK_WAIT_LOG']:
                del os.environ[name]
            code = self.module.main()
        rows = json.loads((self.output / 'results.json').read_text(encoding='utf-8'))
        return code, {row['Method'].split('.')[1]: row for row in rows}, text.getvalue()

    def log(self, name: str) -> str:
        return (self.output / 'logs' / name).read_text(encoding='utf-8')

    def failed(self) -> list[str]:
        (self.folder / 'work').mkdir(exist_ok=True)
        files.remove_tree(self.folder / 'work/unity')
        files.copy_tree(self.output, self.folder / 'work/unity')
        return test_names.failed_tests('unity', self.folder / 'work', 0)


def green_group(folder: Path) -> None:
    bench = Bench(folder, 'A', 'B', 'Skips', 'Single', Single={'group': False})
    code, rows, text = bench.run()
    check(code == 0 and {name: row['Result'] for name, row in rows.items()} == {'A': 'PASS', 'B': 'PASS', 'Skips': 'SKIP', 'Single': 'PASS'}, f'Each member has its own result: {rows}\n{text}')
    check(len(bench.starts) == 2, f'Three share an editor, the unmarked one has its own: {bench.starts}')
    check('body of N.A.Run A' in bench.log('A.Run.log') and 'N.B.Run' not in bench.log('A.Run.log') and 'start of the editor' not in bench.log('A.Run.log'),
          f"Each has its own part of the log and its own variables: {bench.log('A.Run.log')}")
    check(bench.log('A.Run.result.txt') == 'numbers of N.A.Run' and bench.log('B.Run.result.txt') == 'numbers of N.B.Run', 'The text file that both write is kept for each')
    seed = re.search(r'--group-seed (\d+) gives', text)[1]
    order = re.search(r'Group 1, in one editor: (.*)', text)[1]
    check(re.search(r'Group 1, in one editor: (.*)', bench.run('--group-seed', seed)[2])[1] == order, 'The logged seed gives the same order')
    check(len({re.search(r'Group 1, in one editor: (.*)', bench.run('--group-seed', str(seed))[2])[1] for seed in range(6)}) > 1, 'Other seeds give other orders')
    for how in ({'arguments': ['--each-alone']}, {'variables': {unity_groups.SWITCH: 'off'}}):
        code, rows, _ = bench.run(*how.get('arguments', []), **how.get('variables', {}))
        check(code == 0 and sorted(bench.starts) == ['N.A.Run', 'N.B.Run', 'N.Single.Run', 'N.Skips.Run'], f'{how}: each one starts an editor: {bench.starts}')


def covered(folder: Path) -> None:
    """One that only runs others in a fixed order is left out while these share editors, and runs before main."""
    bench = Bench(folder, 'A', 'B', 'Both', Both={'group': False, 'coveredByGroups': ['N.A.Run', 'N.B.Run']})
    code, rows, text = bench.run()
    check(code == 0 and set(rows) == {'A', 'B'} and 'N.Both.Run is left out' in text, f'Left out when both others run: {rows}\n{text}')
    for how in ({'arguments': ['--each-alone']}, {'variables': {unity_groups.SWITCH: 'off'}}, {'arguments': ['--methods', 'N.A.Run,N.Both.Run']}):
        code, rows, text = bench.run(*how.get('arguments', []), **how.get('variables', {}))
        check(code == 0 and rows.get('Both', {}).get('Result') == 'PASS', f'{how}: it runs: {rows}\n{text}')


def leaked_state(folder: Path) -> None:
    """The point of it all: what one leaves behind is found, stays red, and can be run again by name."""
    bench = Bench(folder, 'Leaks', 'Victim', 'C')
    code, rows, text = bench.run('--methods', 'N.C.Run>N.Leaks.Run>N.Victim.Run')
    name = 'N.C.Run>N.Leaks.Run>N.Victim.Run'
    check(code == 1 and list(rows) == ['Victim'] and rows['Victim']['Result'] == 'FAIL' and rows['Victim']['Sequence'] == name
          and 'depends on state: red in one editor after C.Run, Leaks.Run (exit 1), green alone' in rows['Victim']['Detail'], f'A sequence finds the leak: {rows}\n{text}')
    check('Exception: found what was left behind' in text and 'found what was' in bench.log('_group.Victim.Run.log') and 'found' not in bench.log('Victim.Run.log'),
          f'The output says why, and the logs of both runs are kept: {text}')
    check(bench.failed() == [f'unity:{name}'], f'The failed test is named with the ones before it: {bench.failed()}')
    seen = set()
    for seed in range(8):   # each order: red when, and only when, the victim comes after
        code, rows, text = bench.run('--group-seed', str(seed))
        order = re.search(r'Group 1, in one editor: (.*)', text)[1].split(', ')
        after = order.index('Victim.Run') > order.index('Leaks.Run')
        seen.add(after)
        check(code == int(after) and rows['Victim']['Result'] == ('FAIL' if after else 'PASS') and rows['Leaks']['Result'] == rows['C']['Result'] == 'PASS', f'Order {order}: {rows}')
        if after:
            before = [f'N.{one}' for one in order[:order.index('Victim.Run')]]
            check(bench.failed() == ['unity:' + '>'.join([*before, 'N.Victim.Run'])], f'The name has the order of the run: {bench.failed()}')
            check(collections.Counter(bench.starts) == {unity_groups.METHOD: 1, 'N.C.Run': 1, 'N.Leaks.Run': 1, 'N.Victim.Run': 1}, f'Each member runs again alone: {bench.starts}')
    check(seen == {True, False}, 'Both orders were seen')


def other_failures(folder: Path) -> None:
    bench = Bench(folder / 'a', 'Leaks', 'Needs', 'Broken')
    code, rows, text = bench.run('--methods', 'N.Leaks.Run>N.Needs.Run')
    check(code == 0 and rows['Needs']['Result'] == 'PASS', f'It passes after the one whose state it needs: {rows}')
    code, rows, text = bench.run('--methods', '>N.Needs.Run')
    check(code == 1 and rows['Needs']['Sequence'] == '>N.Needs.Run' and 'depends on state' not in rows['Needs']['Detail'], f'and is red alone: {rows}')
    for seed in range(8):
        code, rows, text = bench.run('--group-seed', str(seed))
        order = re.search(r'Group 1, in one editor: (.*)', text)[1].split(', ')
        hidden = order.index('Needs.Run') > order.index('Leaks.Run')
        check(code == 1 and rows['Broken']['Result'] == 'FAIL' and not rows['Broken'].get('Sequence') and 'depends on state' not in rows['Broken']['Detail'], f'Red both times is a plain failure: {rows}')
        check(rows['Needs']['Result'] == 'FAIL' and ('red alone, green in one editor' in rows['Needs']['Detail']) == hidden, f'Red alone is red, also when the group hides it: {order} {rows}')
        check(('unity:>N.Needs.Run' in bench.failed()) == hidden, f'and runs alone again by its name: {bench.failed()}')
    for bad, why in (('Crashes', 'exit 5'), ('Hangs', 'timeout'), ('NoEnd', 'returned without LiberaVerification.End'), ('Slows', 'left Time.captureDeltaTime')):
        bench = Bench(folder / bad, 'A', bad, 'B')
        code, rows, text = bench.run('--methods', f'N.A.Run>N.{bad}.Run')
        check(code == 1 and rows[bad]['Result'] == 'FAIL' and why in rows[bad]['Detail'], f'{bad}: {rows}\n{text}')
        for seed in range(3):
            code, rows, text = bench.run('--group-seed', str(seed))
            check(code == 1 and [name for name, row in rows.items() if row['Result'] == 'FAIL'] == [bad] and len(rows) == 3, f'{bad}: the others have results of their own: {rows}\n{text}')


def cut_off_report(folder: Path) -> None:
    """The editor was stopped in the middle of a line of its report, and of a character: that member is red with a reason, the others have results."""
    for bad, why in (('Cuts', 'the editor ended: exit 5'), ('CutsQuiet', 'no whole result in the report'), ('CutsGoes', 'no whole result in the report')):
        bench = Bench(folder / bad, 'A', bad, 'B')
        code, rows, text = bench.run('--methods', f'N.A.Run>N.{bad}.Run')
        check(code == 1 and rows[bad]['Result'] == 'FAIL' and why in rows[bad]['Detail'], f'{bad}: {rows}\n{text}')
        for seed in range(3):
            code, rows, text = bench.run('--group-seed', str(seed))
            check(code == 1 and {name: row['Result'] for name, row in rows.items()} == {'A': 'PASS', 'B': 'PASS', bad: 'FAIL'}, f'{bad}: {rows}\n{text}')


def grouping(folder: Path) -> None:
    entries = {f'N{number}': {'group': True, 'draws': number % 3 != 0, 'loop': number % 4 == 0} for number in range(40)} | {
        'no': {}, 'fresh': {'group': True, 'freshProject': True}, 'next': {'group': True, 'after': 'N1'}, 'timed': {'group': True, 'timed': True}}
    groups = unity_groups.make_groups(list(entries), entries, 7)
    check(sorted(method for group in groups for method in group) == sorted(f'N{number}' for number in range(40)), f'Every member once: {groups}')
    check(all(1 < len(group) <= unity_groups.SIZE and len({(entries[method]['draws'], entries[method]['loop']) for method in group}) == 1
              for group in groups), f'Small groups with the same arguments, Play mode apart: {groups}')
    check(unity_groups.make_groups(['N1'], entries, 7) == [], 'One alone is no group')


def sources(folder: Path) -> None:
    """A member must end through LiberaVerification.End and must not need the editor's loop unless its entry says so: Exit would end the
    whole group, and the group would go on during Play mode."""
    entries = json.loads(MANIFEST.read_text(encoding='utf-8'))['verifications']
    texts = collections.defaultdict(str)
    for file in MANIFEST.parent.rglob('*.cs'):
        text = file.read_text(encoding='utf-8-sig')
        for name in set(re.findall(r'class (\w+)', text)):
            texts[name] += text
    members = [method for method, entry in entries.items() if entry.get('group')]
    check(len(members) > 40, f'Only {len(members)} verifications share an editor')
    for method, entry in entries.items():
        for part in entry.get('coveredByGroups', []):
            check(unity_groups.can_share(entries.get(part, {})), f'{method} is covered by {part}, which shares no editor')
    for method in members:
        text = texts[method.split('.')[-2]]
        found = re.findall(r'EditorApplication\.Exit\(|enterPlayModeOptionsEnabled\s*=\s*true', text)
        if not entries[method].get('loop'):
            found += re.findall(r'EnterPlaymode|isPlaying\s*=[^=]|EditorApplication\.update|EditorApplication\.delayCall|SessionState', text)
        check(unity_groups.can_share(entries[method]), f'{method} is marked "group", but another mark of it forbids that')
        check(text and not found, f'{method} is marked "group" but uses {sorted(set(found))} (see "loop" in docs/design/unity-shared-editor.md)')


def main() -> int:
    root = Path(tempfile.mkdtemp(prefix='liberafx-groups-', dir=paths.scratch_root()))
    try:
        for case in (green_group, covered, leaked_state, other_failures, cut_off_report, grouping, sources):
            case(root / case.__name__)
    finally:
        files.remove_tree(root, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print('OK: Unity verifications that share an editor have their own results and logs, and one that depends on the state of another stays red.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
