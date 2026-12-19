"""Builds the Unreal plugin as it is shipped (copied, not linked), for the editor, the game and the shipping game.

  python Tools/Build-UnrealShippedPlugin.py --engine-root "C:/Program Files/Epic Games/UE_5.9" --output G:/logs
  python Tools/Build-UnrealShippedPlugin.py --engine-root <UE 5.9> <UE 5.8> --output G:/logs --clean

Without --clean it builds incrementally in a project that stays in --place (suite unreal-ship). --clean runs the release's own
Build-UnrealBinaryPlugin.py from nothing (suite unreal-ship-clean). It takes the Unreal lock only for the build. Ending it
in any way ends the build too. How: Tools/liberatools/unreal_ship_build.py."""
import argparse
import sys
import time

from liberatools import engine_run, files, processes
from liberatools.packaging import Engine, PackagingFailed
from liberatools.unreal_ship_build import build_clean, build_warm, default_place


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine-root', type=files.full_path, nargs='+', required=True)
    parser.add_argument('--output', type=files.full_path, required=True, help='the folder for the logs')
    parser.add_argument('--place', type=files.full_path, default=default_place(), help='where it builds: a short path, as Windows allows 259 characters (default: %(default)s)')
    parser.add_argument('--clean', action='store_true')
    options = parser.parse_args()
    failed = False
    for root in options.engine_root:
        started = time.monotonic()
        try:
            engine = Engine.at(root)
            with processes.children_end_with_me():
                (build_clean if options.clean else build_warm)(engine, options.place, options.output)
            print(f'PASS: the shipped plugin builds for Unreal {engine.version} ({time.monotonic() - started:.0f}s)')
        except PackagingFailed as error:
            print(f'FAIL: {error}')
            failed = True
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())
