"""One test for every engine (#602): writes the scenes that the engines play, and judges what they wrote.

  python Tools/Engine-Tests.py scenes <file.json>
  python Tools/Engine-Tests.py check <records>      <records>/<engine>.<renderer>/<test>.<scene>.json, one folder for each run

The tests are the files in Tests/Engines; docs/design/engine-tests.md says how to write one."""
import argparse
import sys
from pathlib import Path

from liberatools import engine_tests

TESTS = Path(__file__).resolve().parents[1] / 'Tests/Engines'


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('what', choices=['scenes', 'check'])
    parser.add_argument('path', type=Path)
    parser.add_argument('--fixtures', type=Path, help='needed for scenes')
    options = parser.parse_args()
    tests = engine_tests.load(TESTS)
    if options.what == 'scenes':
        if not options.fixtures:
            parser.error('scenes needs --fixtures')
        engine_tests.write_scenes(tests, options.path, options.fixtures)
        return 0
    columns = sorted(folder.name for folder in options.path.iterdir() if folder.is_dir())
    if not columns:
        print(f'FAIL: no engine wrote anything into {options.path}')
        return 1
    wrong, apart = [], []
    wide = max(len(test.name) for test in tests)
    print(' ' * wide, *columns, sep='  ')
    for test in tests:
        results = [engine_tests.judge(test, column, options.path / column) for column in columns]
        print(test.name.ljust(wide), *(result.ljust(len(column)) for (result, _), column in zip(results, columns)), sep='  ')
        right = [column for (result, _), column in zip(results, columns) if result == 'PASS']
        apart += [f'FAIL {text}' for text in engine_tests.engines_apart(test, options.path, right)]
        wrong += [f'FAIL {test.name} in {column}: {text}' for (result, text), column in zip(results, columns) if result == 'FAIL']
    if wrong or apart:
        print(*wrong, *apart, sep='\n')
    asked = len(tests) * len(columns)
    print(f"{'FAIL' if wrong or apart else 'OK'}: {asked - len(wrong)} of {asked} answers are right ({len(tests)} questions, {len(columns)} renderers); {len(apart)} differ between engines.")
    return 1 if wrong or apart else 0


if __name__ == '__main__':
    sys.exit(main())
