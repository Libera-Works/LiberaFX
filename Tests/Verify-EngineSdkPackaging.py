"""Verifies a packaged SDK: every file against sdk-manifest.json, and for Unity and Godot the copy-ready folder and its native
libraries. What it checks: Tools/liberatools/package_checks.py.

  python Tests/Verify-EngineSdkPackaging.py --engine Unity --artifact-root C:/SdkStaging/Unity"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Tools'))
from liberatools import files, package_checks, packaging


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', choices=('Core', *packaging.COPY_READY), required=True)
    parser.add_argument('--artifact-root', type=files.full_path, required=True)
    options = parser.parse_args()
    return packaging.run_command(lambda: print(package_checks.check_artifact(options.artifact_root, options.engine)))


if __name__ == '__main__':
    sys.exit(main())
