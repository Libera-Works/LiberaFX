"""Compiles the Unity package of this checkout for every supported Unity version that is installed, without starting an editor
(once, when a change adds a package that no project on this machine has compiled):
as the editor does, and what goes into a game also as a release and as a development player.
Tools/liberatools/unity_compile.py says how. Errors are file:line in the checkout; warnings are only counted.

An editor that is not installed, or an assembly whose package no project of that editor has compiled yet, is a named skip
(LIBERA-SKIP) under Tools/test-skip-allowlist.json. Exit code: 0 everything that could be compiled did, 1 an error or a skip that
is not allowed, 77 nothing was compiled at all.

  python Tools/Compile-UnityPackage.py --output <folder> [--editors 6000.3,7000.0] [--repo <checkout>]"""
import argparse
import sys
import time
from pathlib import Path

from liberatools import paths, unity_compile, unity_template
from liberatools.test_skips import Skip, unallowed_skips

SUPPORTED = '6000.3,7000.0'


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output', type=Path, required=True, help='a folder for the compiled assemblies and response files, one subfolder per editor and build')
    parser.add_argument('--editors', default=SUPPORTED, help=f'version lines; the newest installed editor of each is used (default {SUPPORTED})')
    parser.add_argument('--repo', type=Path, default=paths.REPOSITORY, help='the checkout whose package is compiled (default: this one)')
    options = parser.parse_args()
    repository, output = options.repo.resolve(), options.output.resolve()
    errors, skips, compiled = [], [], 0
    try:
        assemblies = unity_compile.read_assemblies(repository, unity_compile.package_files(repository))
        if not assemblies:
            raise unity_compile.CannotCheck(f'no .asmdef under {repository / unity_compile.PACKAGE}')
        for line in options.editors.split(','):
            begin, version = time.monotonic(), unity_compile.find_editor(line)
            if not version:
                skips.append(Skip(unity_compile.SUITE, f'editor:{line}', f'no Unity {line} is installed'))
                continue
            try:
                unity_template.make_packages(version)
            except RuntimeError as error:   # no licence, for example: what needs the package is then a named skip below
                print(error)
            for build in unity_compile.BUILDS:
                found, missing = unity_compile.compile_package(repository, version, assemblies, output / version / build.replace(' ', '-'), build)
                errors += [f'{error} [Unity {version}, {build}]' for error in found]
                skips += [skip for skip in missing if skip not in skips]
            compiled += 1
            print(f'  {time.monotonic() - begin:.1f}s', flush=True)
    except unity_compile.CannotCheck as error:
        errors.append(f'error: {error}')
    for error in errors:
        print(error)
    for skip in skips:
        print(f'LIBERA-SKIP [{skip.test}] {{{skip.condition}}} {skip.reason}')
    refused = unallowed_skips('unity', skips)
    for skip in refused:
        print(f'FAIL: {skip.test} {{{skip.condition}}} was skipped, and {paths.SKIP_ALLOWLIST} does not allow that')
    if errors or refused:
        print(f'FAIL: the Unity package: {len(errors)} error(s), {len(refused)} skip(s) that are not allowed')
        return 1
    print(f'OK: the Unity package compiles for {compiled} Unity version(s), as editor and as player.' if compiled else 'SKIP: no supported Unity is installed.')
    return 0 if compiled else 77


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
