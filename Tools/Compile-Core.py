"""Compiles Core and its native tests with GCC, with Clang and for the web, and all of Core as one file, before GitHub does (#462).
Tools/liberatools/core_compile.py says what is built and what is left out.

A compiler that is not installed is a named skip (LIBERA-SKIP) under Tools/test-skip-allowlist.json. Exit code: 0 everything that
could be compiled did and the tests pass, 1 a fault or a skip that is not allowed, 77 nothing was compiled at all.
Builds and tests run under the compile lock.

  python Tools/Compile-Core.py --output <folder> [--only gcc,clang,one-file,web] [--jobs <n>]"""
import argparse
import concurrent.futures
import os
import subprocess
import sys
import time
from pathlib import Path

from liberatools import core_compile, engine_lock, engine_run, paths, processes
from liberatools.test_skips import unallowed_skips


def make(build: core_compile.Build, compiler: str, output: Path, jobs: int) -> list[str]:
    """Builds, prints what came of it, and returns the faults."""
    begin, folder, log = time.monotonic(), output / build.name, output / f'{build.name}.log'
    with open(log, 'wb') as out:
        code = 0
        for command in (core_compile.configure(paths.REPOSITORY, build, compiler, folder), core_compile.build_command(build, folder, jobs)):
            code = code or subprocess.run(command, stdout=out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                          env=core_compile.environment(compiler)).returncode
    text = log.read_text(encoding='utf-8', errors='replace')
    faults = core_compile.failures(text)
    lines = [f'{"OK" if not code else "FAIL"}: {build.name}, {time.monotonic() - begin:.0f} s, {compiler}']
    for name, reasons in faults:
        lines += [f'  {name}', *(f'    {reason}' for reason in reasons or ['no reason was recognised, see the log'])]
    if code and not faults:
        lines += [f'  {line}' for line in text.splitlines()[-15:]]
    print('\n'.join(lines + ([f'  log: {log}'] if code else [])), flush=True)
    return [f'{build.name}: {name}' for name, _ in faults] or ([f'{build.name}: exit {code}'] if code else [])


def test(build: core_compile.Build, compiler: str, output: Path, jobs: int) -> list[str]:
    for name, reason in core_compile.left_out(build).items():
        print(f'  not run with {build.name}: {name} ({reason})')
    begin = time.monotonic()
    done = subprocess.run(core_compile.test_command(build, output / build.name, jobs), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                          encoding='utf-8', errors='replace', env=core_compile.environment(compiler))
    if done.returncode:
        print(done.stdout)
    print(f'{"FAIL" if done.returncode else "OK"}: the tests with {build.name}, {time.monotonic() - begin:.0f} s', flush=True)
    return [f'{build.name}: the tests'] if done.returncode else []


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    names = [build.name for build in core_compile.BUILDS]
    parser.add_argument('--output', type=Path, required=True, help='a folder for the builds; one that is kept makes the next run short')
    parser.add_argument('--only', default=','.join(names), help=f'the builds to make (default {",".join(names)})')
    parser.add_argument('--jobs', type=int, default=os.cpu_count() or 4, help='compilers at a time (default: one for each processor)')
    options = parser.parse_args()
    wanted, output = options.only.split(','), options.output.resolve()
    if unknown := set(wanted) - set(names):
        parser.error(f'no build is named {", ".join(sorted(unknown))}')
    output.mkdir(parents=True, exist_ok=True)
    builds = [build for build in core_compile.BUILDS if build.name in wanted]
    compilers = {name: core_compile.find_compiler(name) for name in dict.fromkeys(build.compiler for build in builds)}
    skips = [core_compile.missing(name) for name, path in compilers.items() if not path]
    builds = [build for build in builds if compilers[build.compiler]]
    faults = []
    locks = engine_lock.EngineLocks()
    if builds:
        with locks.held('compile', 'Core with GCC, Clang and Emscripten'):
            # The one-file build is two long compilers; beside the others they cost no time.
            long = [build for build in builds if build.targets]
            with concurrent.futures.ThreadPoolExecutor(1) as beside:
                waiting = [beside.submit(make, build, compilers[build.compiler], output, 2) for build in long]
                for build in builds:
                    if build not in long:
                        faults += make(build, compilers[build.compiler], output, options.jobs)
                for one in waiting:
                    faults += one.result()
            # Also after a fault, so that one run tells everything.
            for build in builds:
                if build.tests:
                    faults += test(build, compilers[build.compiler], output, min(options.jobs, 16))
    for skip in skips:
        print(f'LIBERA-SKIP [{skip.test}] {{{skip.condition}}} {skip.reason}')
    refused = unallowed_skips('core', skips)
    for skip in refused:
        print(f'FAIL: {skip.test} {{{skip.condition}}} was skipped, and {paths.SKIP_ALLOWLIST} does not allow that')
    if faults or refused:
        print(f'FAIL: Core with other compilers, {len(faults)} fault(s):', *(f'  {fault}' for fault in faults), sep='\n')
        return 1
    print(f'OK: Core compiles as {", ".join(build.name for build in builds)}.' if builds else 'SKIP: no compiler is installed.')
    return 0 if builds else 77


if __name__ == '__main__':
    engine_run.open_output()
    with processes.children_end_with_me():
        sys.exit(main())
