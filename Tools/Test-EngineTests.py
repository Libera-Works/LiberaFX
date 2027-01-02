"""Tools/Engine-Tests.py without an engine: right records pass, wrong ones and missing ones do not (#602)."""
import contextlib
import copy
import importlib.util
import io
import json
import sys
import tempfile
from pathlib import Path
from unittest import mock

from liberatools import engine_tests
from liberatools.engine_tests import Record, Scene, Test, must

failures = []


def expect(what: str, found: tuple[str, str], result: str, text: str = '') -> None:
    if found[0] != result or text not in found[1]:
        failures.append(f'{what}: {found}, expected {result} with "{text}"')


def two_live(records: dict[str, Record]) -> None:
    must(len(records['one']['end'].same_living('a', 'b')) == 2, 'two live')


def particle(key: int, x: float) -> list[float]:
    return [key, x, 0, 0, 1, 1, 1, 1, 1, 1]


def main() -> int:
    test = Test('t', 'q?', {'one': Scene('a/a.lfxp', cpu=('a',), gpu={'b': 0}).step(2, move=(1, 0, 0)).read('end')}, two_live, {'unreal': 'no such node'})
    right = {'error': '', 'reads': {'end': {'effects': [{'playing': True, 'error': '', 'time': 0, 'blend': 1, 'together': 1, 'values': {}, 'nodes': {}, 'drawn': 0, 'draws': 0, 'unborn': 0, 'particles': 0, 'fluids': [], 'points': [], 'gathers': [], 'simulated': [], 'ribbons': '', 'joined': [0, 0]}], 'shared': {}, 'dangling': [], 'heard': [], 'signals': [], 'published': {}, 'instances': {}, 'topologies': {}, 'blended': {}, 'felt': {}, 'pushes': 0, 'births': {}, 'cpu': {'a': [particle(1, 0), particle(2, 5)]}, 'gpu': {'b': [particle(1, 0), particle(2, 5)]}}}, 'frames': {}}
    with tempfile.TemporaryDirectory() as folder:
        def judged(record: dict | str | None, column: str = 'godot.mobile') -> tuple[str, str]:
            place = Path(folder) / column
            place.mkdir(exist_ok=True)
            file = place / 't.one.json'
            file.unlink(missing_ok=True)
            if record is not None:
                file.write_text(record if isinstance(record, str) else json.dumps(record), encoding='utf-8')
            return engine_tests.judge(test, column, place)

        def changed(change) -> dict:
            other = copy.deepcopy(right)
            change(other)
            return other
        expect('a right record', judged(right), 'PASS')
        expect('no record', judged(None), 'FAIL', 'no record')
        expect('half a record', judged('{"reads": '), 'FAIL', 'JSON')
        expect('the engine told an error', judged(changed(lambda r: r.update(error='Play: x'))), 'FAIL', 'Play: x')
        expect('nothing read', judged(changed(lambda r: r['reads'].clear())), 'FAIL', "did not read 'end'")
        expect('one side has another particle', judged(changed(lambda r: r['reads']['end']['gpu']['b'].pop())), 'FAIL', 'only on the CPU [2]')
        expect('both have one', judged(changed(lambda r: (r['reads']['end']['gpu']['b'].pop(), r['reads']['end']['cpu']['a'].pop()))), 'FAIL', 'two live')
        expect('an ID twice', judged(changed(lambda r: r['reads']['end']['cpu']['a'].append(particle(1, 0)))), 'FAIL', 'twice')
        expect('not asked', judged(None, 'godot.gl_compatibility'), 'NONE', 'needs the GPU particles')
        expect('no such feature, nothing played', judged(None, 'unreal.sm6'), 'OK', 'no such node')
        expect('no such feature, a wrong answer', judged(changed(lambda r: r['reads'].clear()), 'unreal.sm6'), 'OK', 'no such node')
        expect('the feature has come', judged(right, 'unreal.sm6'), 'FAIL', 'take that line out')
        judged(right, 'unity.builtin')
        judged(right)
        apart = engine_tests.engines_apart(test, Path(folder), ['godot.mobile', 'unity.builtin'])
        if apart:
            failures.append(f'the same records are apart: {apart}')
        judged(changed(lambda r: r['reads']['end']['gpu']['b'].__setitem__(1, particle(2, 5.1))), 'unity.builtin')
        apart = engine_tests.engines_apart(test, Path(folder), ['godot.mobile', 'unity.builtin'])
        if len(apart) != 1 or 'unity.builtin' not in apart[0]:
            failures.append(f'an engine with another answer is not told: {apart}')
    tests = engine_tests.load(Path(__file__).resolve().parents[1] / 'Tests/Engines')
    if len(tests) < 4:
        failures.append(f'only {len(tests)} tests in Tests/Engines')

    with tempfile.TemporaryDirectory() as folder:
        for named in ("{'a/b': Scene('x.lfxp')}", "{'a': Scene('x.lfxp', view=View(1)).step(1).picture('c:d')}"):
            (Path(folder) / 'q.py').write_text(f'"""q?"""\nfrom liberatools.engine_tests import Scene, View\nSCENES = {named}\ndef check(records): pass\n', encoding='utf-8')
            try:
                engine_tests.load(Path(folder))
                failures.append(f'a name that no file can have is taken: {named}')
            except ValueError as error:
                if 'gives its name to a file' not in str(error):
                    failures.append(f'a name that no file can have: {error}')

    all_pass = Test('t', 'q?', test.scenes, two_live, {})
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)

        def write_record(column: str) -> None:
            place = root / column
            place.mkdir(exist_ok=True)
            (place / 't.one.json').write_text(json.dumps(right), encoding='utf-8')

        def checked(what: str, wanted_code: int, expect_arg: str | None = None, *must_have: str) -> None:
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = engine_tests.check_records([all_pass], root, engine_tests.parse_expect(expect_arg))
            text = out.getvalue()
            if code != wanted_code or any(part not in text for part in must_have):
                failures.append(f'{what}: exit {code} (expected {wanted_code}), expected {must_have} in:\n{text}')

        write_record('godot.mobile')
        write_record('unity.builtin')
        checked('missing engine', 1, None, 'FAIL', 'unreal')
        (root / 'unreal.deferred').mkdir()
        checked('empty folder', 1, None, 'FAIL', 'unreal.deferred')
        write_record('unreal.deferred')
        checked('everything present', 0, None, 'OK:')
        (root / 'godot.gl_compatibility').mkdir()   # its player started, and no scene is for it
        checked('empty folder of a renderer that is not asked', 0, None, 'OK:', 'NONE')
        (root / 'other.renderer').mkdir()
        checked('unknown folder', 1, None, 'FAIL', 'other.renderer')
        (root / 'other.renderer').rmdir()
        checked('unexpected folder with --expect', 1, 'unreal.deferred', 'FAIL', 'godot.mobile', 'unity.builtin')
        checked('missing expected renderer with --expect', 1, 'unreal.deferred,unity.urp', 'FAIL', 'unity.urp')
        checked('unknown renderer in --expect', 1, 'unreal.bogus', 'FAIL', 'unreal.bogus')

    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        (root / 'unreal.deferred').mkdir()
        (root / 'unreal.deferred' / 't.one.json').write_text(json.dumps(right), encoding='utf-8')
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = engine_tests.check_records([all_pass], root, engine_tests.parse_expect('unreal.deferred'))
        if code != 0 or 'OK:' not in out.getvalue():
            failures.append(f'one engine alone with --expect: exit {code}\n{out.getvalue()}')

        (root / 'unreal.deferred' / 't.one.json').unlink()
        spec = importlib.util.spec_from_file_location('engine_tests_cli', Path(__file__).with_name('Engine-Tests.py'))
        cli = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cli)
        cli_out = io.StringIO()
        with mock.patch.object(sys, 'argv', ['Engine-Tests.py', 'check', str(root), '--expect', 'unreal.deferred']), contextlib.redirect_stdout(cli_out):
            cli_code = cli.main()
        if cli_code != 1 or 'FAIL' not in cli_out.getvalue() or 'unreal.deferred' not in cli_out.getvalue():
            failures.append(f'CLI --expect on empty folder: exit {cli_code}\n{cli_out.getvalue()}')

    print(*[f'FAIL: {failure}' for failure in failures] or [f'OK: the judge of the tests for every engine; {len(tests)} tests load.'], sep='\n')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
