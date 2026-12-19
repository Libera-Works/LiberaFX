"""Writes the SDK sources for one engine (or only the Core) to a new folder outside the repository, with VERSION.json and the
SHA-256 of every file in sdk-manifest.json. Nothing is published or installed.

  python Tools/Export-EngineSdk.py --engine Unity --output-directory C:/SdkStaging/ForUnity --build-version 2026.12.1"""
import argparse
import sys
from pathlib import Path

from liberatools import packaging, paths


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', choices=packaging.ENGINES, required=True)
    parser.add_argument('--output-directory', type=Path, required=True, help='a new folder in an existing one, as an absolute path')
    parser.add_argument('--build-version', type=packaging.build_version, help='year.month.build')
    parser.add_argument('--allow-dirty', action='store_true', help='for local development: the manifest says that the sources are not those of the commit')
    options = parser.parse_args()
    return packaging.run_command(lambda: packaging.export_sdk(paths.REPOSITORY, options.engine, options.output_directory, options.build_version, options.allow_dirty))


if __name__ == '__main__':
    sys.exit(main())
