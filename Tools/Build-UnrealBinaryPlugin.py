"""Builds the Unreal plugin with its binaries, so that a project needs no compiler: <output>/UE<version>/LiberaRuntimeForUnreal.

  python Tools/Build-UnrealBinaryPlugin.py --unreal-engine-root "C:/Program Files/Epic Games/UE_5.9" --output-directory C:/SdkStaging/Binary

With --dry-run it only puts the plugin's files there: no engine, no lock. A build takes a compile slot (engine_lock.py), and ends when this
command is ended."""
import argparse
import contextlib
import re
import sys
from pathlib import Path

from liberatools import engine_lock, files, packaging, paths, processes


def engine_version(text: str) -> str:
    if not re.fullmatch(r'[0-9]+\.[0-9]+', text):
        raise ValueError
    return text


def build(options: argparse.Namespace) -> None:
    engine = None
    if not options.dry_run:
        if not options.unreal_engine_root:
            raise packaging.PackagingFailed('Give --unreal-engine-root (for example "C:/Program Files/Epic Games/UE_5.9"), or use --dry-run.')
        engine = packaging.Engine.at(options.unreal_engine_root, options.engine_version)
    version = engine.version if engine else options.engine_version or packaging.newest_supported(paths.REPOSITORY)
    with engine_lock.EngineLocks().compiling('Unreal binary plugin build', unreal=True) if engine else contextlib.nullcontext():
        packaging.build_unreal_plugin(paths.REPOSITORY, options.output_directory, engine, version, options.target_platforms, options.build_version, options.allow_dirty)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--unreal-engine-root', type=files.full_path)
    parser.add_argument('--output-directory', type=Path, required=True, help='a new folder in an existing one, as an absolute path; short on Windows')
    parser.add_argument('--engine-version', type=engine_version, help='such as 5.9 (default: what the engine says; without one the newest supported)')
    parser.add_argument('--target-platforms', default=packaging.unreal_platform(), help='default: %(default)s')
    parser.add_argument('--build-version', type=packaging.build_version, help='year.month.build')
    parser.add_argument('--allow-dirty', action='store_true')
    parser.add_argument('--dry-run', action='store_true')
    options = parser.parse_args()
    with processes.children_end_with_me():
        return packaging.run_command(lambda: build(options))


if __name__ == '__main__':
    sys.exit(main())
