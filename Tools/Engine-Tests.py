"""One test for every engine (#602): writes the scenes that the engines play, and judges what they wrote.

  python Tools/Engine-Tests.py scenes <file.json> --fixtures <dir>
  python Tools/Engine-Tests.py check <records> [--expect <r1,r2,...>]
      <records>/<engine>.<renderer>/<test>.<scene>.json, one folder for each run; --expect defaults to one renderer of each engine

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
    parser.add_argument('--expect', help='needed for check: renderers separated by commas; default: one renderer of each engine')
    options = parser.parse_args()
    tests = engine_tests.load(TESTS)
    if options.what == 'scenes':
        if options.expect is not None:
            parser.error('scenes does not take --expect')
        if not options.fixtures:
            parser.error('scenes needs --fixtures')
        engine_tests.write_scenes(tests, options.path, options.fixtures)
        return 0
    return engine_tests.check_records(tests, options.path, engine_tests.parse_expect(options.expect))


if __name__ == '__main__':
    sys.exit(main())
