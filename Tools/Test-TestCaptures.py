"""Checks Tools/liberatools/test_captures.py (#279), which the engine runners use to give each engine test its capture folder and
to mark failed tests, and Select-Tests uses for the end-of-run summary. Works in a scratch folder."""
import os
import sys
import tempfile
from pathlib import Path

from liberatools import files, paths, test_captures as captures


def check(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(f'Test-TestCaptures: {message}')


def main() -> None:
    scratch = Path(tempfile.mkdtemp(prefix='test-captures-', dir=paths.scratch_root()))
    try:
        # Off unless Select-Tests set the root: no folder, nothing for the engines.
        os.environ.pop('LIBERAFX_TEST_CAPTURES', None)
        check(captures.capture_root('unity') is None, 'no root without LIBERAFX_TEST_CAPTURES')
        check(captures.open_capture('unity', 'A.Run') is None, 'and no folder for a test')
        captures.complete_capture(None, True)
        captures.complete_all('unity', ['A.Run'])

        os.environ['LIBERAFX_TEST_CAPTURES'] = str(scratch)
        unity = captures.capture_root('unity')
        check(unity == scratch / 'unity', f'the engine folder is under the root ({unity})')
        check(captures.capture_name('Libera.GPU.Render.X') == 'Libera.GPU.Render.X', 'test paths keep their dots')
        check(captures.capture_name('a:b/c*d') == 'a_b_c_d', 'characters Windows refuses become _')
        check(captures.capture_name(' . ') == '_', 'a name never becomes empty')

        # A passed test keeps its name; a failed one becomes FAIL_<name>; a test that saved nothing leaves no folder.
        passed = captures.open_capture('unity', 'Passed.Run')
        check(passed == unity / 'Passed.Run' and passed.is_dir(), 'the folder of a test is created')
        (passed / 'a.png').write_bytes(b'1')
        captures.complete_capture(passed, False)
        check(passed.is_dir(), 'a passed test keeps its folder')
        failed = captures.open_capture('unity', 'Failed.Run')
        (failed / 'a.png').write_bytes(b'1')
        (failed / 'b.png').write_bytes(b'1')
        stale = unity / 'FAIL_Failed.Run'
        stale.mkdir()
        (stale / 'old.png').write_bytes(b'1')
        captures.complete_capture(failed, True)
        check(not failed.exists() and sorted(item.name for item in stale.iterdir()) == ['a.png', 'b.png'], 'a failed test is renamed FAIL_, over a stale one')
        empty = captures.open_capture('unity', 'Empty.Run')
        captures.complete_capture(empty, True)
        check(not empty.exists(), 'an empty folder is removed')

        rows = captures.capture_summary(scratch)
        check([(row['Engine'], row['Tests'], row['Images'], row['Failed']) for row in rows] == [('unity', 2, 3, 1)],
              f'the summary counts tests, images and failures ({rows})')
        check(captures.capture_summary(scratch / 'missing') == [], 'a missing root has no rows')

        # One process that ran many tests (Unreal): each folder the engine wrote gets its test's result.
        unreal = captures.open_capture('unreal')
        check(unreal == scratch / 'unreal' and unreal.is_dir(), "without a test it is the engine's own folder")
        for name in ('Libera.Good', 'Libera.Bad_1', 'Libera.Nothing'):
            (unreal / name).mkdir()
        (unreal / 'Libera.Good/a.png').write_bytes(b'1')
        (unreal / 'Libera.Bad_1/a.png').write_bytes(b'1')
        captures.complete_all('unreal', ['Libera.Bad:1'])
        names = sorted(item.name for item in unreal.iterdir())
        check(names == ['FAIL_Libera.Bad_1', 'Libera.Good'], f'the folders of a whole run: {names}')
    finally:
        files.remove_tree(scratch)
    print('Test-TestCaptures: OK')


if __name__ == '__main__':
    sys.exit(main())
