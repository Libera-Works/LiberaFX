"""Tools/Engine-Tests.py without an engine: right records pass, wrong ones and missing ones do not (#602)."""
import copy
import json
import sys
import tempfile
from pathlib import Path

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
    right = {'error': '', 'reads': {'end': {'effects': [{'playing': True, 'error': '', 'time': 0, 'blend': 1, 'together': 1, 'values': {}, 'nodes': {}, 'drawn': 0, 'unborn': 0, 'particles': 0, 'fluids': [], 'points': [], 'gathers': [], 'simulated': [], 'ribbons': '', 'joined': [0, 0]}], 'shared': {}, 'dangling': [], 'heard': [], 'signals': [], 'published': {}, 'instances': {}, 'topologies': {}, 'blended': {}, 'felt': {}, 'pushes': 0, 'births': {}, 'cpu': {'a': [particle(1, 0), particle(2, 5)]}, 'gpu': {'b': [particle(1, 0), particle(2, 5)]}}}, 'frames': {}}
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
    print(*[f'FAIL: {failure}' for failure in failures] or [f'OK: the judge of the tests for every engine; {len(tests)} tests load.'], sep='\n')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
