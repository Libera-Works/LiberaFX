"""Checks the published editor and converter of a desktop package (#333): self-contained, compiled ahead of time into one composite
ReadyToRun image each, and without the debug symbols of third-party libraries.

  python Tools/Check-DesktopPackage.py out/Editor out/Converter
  python Tools/Check-DesktopPackage.py "LIBERA FX.app/Contents/MacOS" Converter"""
import argparse
import sys
from pathlib import Path

from liberatools import files, package_checks, packaging


def check(folders: list[Path]) -> None:
    for folder in folders:
        print(package_checks.check_published_program(folder))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folders', nargs='+', type=files.full_path, metavar='folder', help='a published program: Editor, Converter')
    options = parser.parse_args()
    return packaging.run_command(lambda: check(options.folders))


if __name__ == '__main__':
    sys.exit(main())
