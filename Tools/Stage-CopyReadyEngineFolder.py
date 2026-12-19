"""Makes the folder a user copies into a Unity or Godot project, from Source (Export-EngineSdk.py) and Native (the libraries of
each system) in the artifact's folder.

  python Tools/Stage-CopyReadyEngineFolder.py --engine Unity --artifact-root C:/SdkStaging/Unity"""
import argparse
import sys

from liberatools import files, packaging, paths


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', choices=packaging.COPY_READY, required=True)
    parser.add_argument('--artifact-root', type=files.full_path, required=True)
    options = parser.parse_args()
    return packaging.run_command(lambda: packaging.stage_copy_ready(paths.REPOSITORY, options.engine, options.artifact_root))


if __name__ == '__main__':
    sys.exit(main())
