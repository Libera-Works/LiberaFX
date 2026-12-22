"""Builds the compiler-free Unreal plugin for every supported engine version and zips each for a release:
LiberaForUnreal-<build version>-UE<x.y>-<platform>.zip. It holds a compile slot (engine_lock.py) from the first build to
the last zip, and no other Unreal build starts meanwhile.

  python Tools/Package-UnrealBinaryReleases.py --build-version 2026.12.1 --output-directory C:/SdkStaging/ReleaseAssets

With --dry-run it makes one zip of the plugin's files, without a build and without the lock."""
import argparse
import contextlib
import sys
from pathlib import Path

from liberatools import engine_lock, files, packaging, paths, processes


def package(options: argparse.Namespace) -> None:
    engines = []
    if not options.dry_run:
        engines = [packaging.Engine.at(root) for root in options.unreal_engine_roots] or packaging.installed_engines(paths.REPOSITORY)
    with engine_lock.EngineLocks().compiling(f'Unreal binary plugin packaging {options.build_version}', unreal=True) if engines else contextlib.nullcontext():
        packaging.package_unreal_releases(paths.REPOSITORY, options.output_directory, options.build_version, engines, options.target_platforms, options.work_directory,
                                          options.allow_dirty)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output-directory', type=Path, required=True, help='an absolute path outside the repository')
    parser.add_argument('--build-version', type=packaging.build_version, required=True, help='year.month.build')
    parser.add_argument('--unreal-engine-roots', type=files.full_path, nargs='+', default=[], help=f'default: every supported version under {packaging.EPIC_GAMES}')
    parser.add_argument('--target-platforms', default=packaging.unreal_platform(), help='default: %(default)s')
    parser.add_argument('--work-directory', type=files.full_path, help='where the scratch folder goes: a short path (default: the folder for temporary files)')
    parser.add_argument('--allow-dirty', action='store_true')
    parser.add_argument('--dry-run', action='store_true')
    options = parser.parse_args()
    with processes.children_end_with_me():
        return packaging.run_command(lambda: package(options))


if __name__ == '__main__':
    sys.exit(main())
