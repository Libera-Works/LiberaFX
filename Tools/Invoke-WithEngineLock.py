"""Runs any heavy engine command while holding a slot of its machine-wide lock (#269): an engine (UnrealEditor-Cmd, Unity -batchmode,
Godot) one of that engine (Unity 2 slots, Unreal and Godot 1), a compile (Build.bat, CMake for an engine plugin) one of 'compile' (2).

  python Tools/Invoke-WithEngineLock.py --engine compile --purpose "UE 5.9 build for #153" -- "C:/Program Files/Epic Games/UE_5.9/Engine/Build/BatchFiles/Build.bat" MyProject28Editor Win64 Development G:/.../MyProject28.uproject
  python Tools/Invoke-WithEngineLock.py --engine compile --purpose "GDExtension" -- cmake -S src -B build --then cmake --build build
  python Tools/Invoke-WithEngineLock.py --engine tests --unchanged <build folder> --purpose "#153 .NET suites" -- python .agents/skills/.../run-dotnet-suites.py <results> --all
  python Tools/Invoke-WithEngineLock.py --engine measure --purpose "VM baseline" -- python Tools/Measure-VmBaseline.py --output-directory <new folder>
  python Tools/Invoke-WithEngineLock.py --status     # who holds each engine's slots and the measuring lock now, and who waits

The command is an argument list, never a shell text. --then starts another command under the same lock when the one before
ended with 0. The exit code is that of the last command that ran. Build.bat gets a log file of its own (Tools/liberatools/unreal_build.py).
Who waits longest gets the next slot. --exclusive takes every slot. A compile under an engine's lock is refused, as the tests of that engine would wait for it; start the build and the run one after the other. A script
that builds the Unreal plugin and takes its locks itself needs --unreal-build: both locks are then taken here at the same moment, and the script runs under
them, also with an older copy of the lock, which would block every Unreal build while it waits for a compile slot. --engine tests is for
suites that need no engine, after their build: it may stand in the script of a compile job, whose compile slot is then given back.
--engine check is for
one question, does it compile: a single `dotnet build` that runs beside the compile slots. It gets -m:4 and is ended after 10 minutes (exit code 6).
Build into the folder of the full run, which then has little left to build.
--engine measure takes the
quiet-machine lock for timings: it waits until no other engine or build job runs and keeps new ones out while the command
runs. If running jobs have not ended after LIBERAFX_MEASURE_DRAIN_MINUTES (default 5), it gives the lock back so queued
jobs run, and tries again later. An engine, or a compiler at work, that asked for no lock is waited for as well, for
LIBERAFX_MEASURE_STRAY_MINUTES (default 5); then nothing is measured (exit code 75). One that is there when the command has
ended makes the exit code 76: do not trust the numbers. The load of the machine before and after is printed. Where the locks live and how stale ones are removed: Tools/liberatools/engine_lock.py."""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from liberatools import engine_lock, engine_run, processes, quiet, unreal_build


# The programs that only compile, and those of them that start Unreal's build tool.
BUILT_AGAIN = 5
CHECK_MINUTES = 10
TOO_LONG = 6
UNREAL_BUILDS = {'build', 'runuat'}
COMPILERS = {'cmake', 'ninja', 'make', 'msbuild', *UNREAL_BUILDS}


def copy(job: dict) -> str:
    return f"with the lock of {job['copy']}" if job.get('copy') else 'with an older copy of the lock'


def one_line(words: str) -> str:
    """A command may hold a whole script; the status gives each job one line, and not a very long one."""
    words = ' '.join(words.split())
    return words if len(words) <= 300 else words[:300] + ' ...'


def show_status(engine: str) -> None:
    for name in [engine] if engine else engine_lock.NAMES:
        slots = engine_lock.slot_count(name)
        found = engine_lock.holders(name)
        for holder in found:
            print(f"Engine lock '{name}' slot {holder['slot']}/{slots} is held by process {holder['pid']}: "
                  f"{holder.get('purpose')} ({engine_lock.since(holder)}; {copy(holder)})")
            if name == engine_lock.UNREAL_BUILD and (minutes := engine_lock.idle_minutes(holder)) is not None:
                print(f"  WARNING: process {holder['pid']} holds '{name}' but has no compile slot, for {minutes:.0f} min: it builds nothing, and no other Unreal build can start.")
        if not found:
            print(f"Engine lock '{name}' is free, {slots} slot(s) ({engine_lock.lock_folder()}).")
        for place, job in enumerate(engine_lock.waiting(name), 1):
            print(f"  waits for '{name}', place {place}: process {job['pid']}: {job.get('purpose')} (waiting since {job.get('started')}; {copy(job)})")
    for pid, words in engine_lock.without_ticket():
        print(f'  in no queue, so probably waiting with a copy of before the tickets: process {pid}: {one_line(words)}')


def built(folders: list[Path]) -> dict[Path, tuple[int, int]]:
    """Time and size of every program and library there."""
    return {file: (file.stat().st_mtime_ns, file.stat().st_size) for folder in folders for kind in ('*.dll', '*.exe') for file in folder.rglob(kind)}


def split_commands(words: list[str]) -> list[list[str]]:
    commands: list[list[str]] = [[]]
    for word in words:
        if word == '--then':
            commands.append([])
        else:
            commands[-1].append(word)
    return commands


def check(command: list[str], minutes: float) -> int:
    """One .NET build with a limit."""
    command = [word for word in command if not re.match(r'[-/]{1,2}(m|maxcpucount)(:\d+)?$', word, re.IGNORECASE)] + ['-m:4']
    build = subprocess.Popen([shutil.which(command[0]) or command[0], *command[1:]], env={**os.environ, 'MSBUILDDISABLENODEREUSE': '1'})
    try:
        return build.wait(minutes * 60)
    except subprocess.TimeoutExpired:
        processes.stop_tree(build.pid)
        print(f'The check was ended after {minutes:g} minutes. It says nothing about the code. A longer build goes under --engine compile.', file=sys.stderr)
        return TOO_LONG


def run(command: list[str]) -> int:
    program = shutil.which(command[0])
    if not program:
        print(f'There is no program {command[0]}.', file=sys.stderr)
        return 127
    command = [os.path.abspath(program), *command[1:]]
    # signed: sys.exit cannot take the unsigned code of a crash (3221225477) and would lose it.
    return engine_run.signed(unreal_build.run(command) if Path(program).stem.lower() == 'build' else subprocess.run(command).returncode)


def main() -> int:
    # Whatever stands after "--" belongs to the command, also what looks like an option of this script.
    words = sys.argv[1:]
    cut = words.index('--') if '--' in words else len(words)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', choices=[name for name in engine_lock.NAMES if name != engine_lock.UNREAL_BUILD], default='')
    parser.add_argument('--purpose', default='')
    parser.add_argument('--timeout-minutes', type=float, default=240)
    parser.add_argument('--exclusive', action='store_true')
    parser.add_argument('--unreal-build', action='store_true', help='with --engine compile: the command is a script that builds the Unreal plugin')
    parser.add_argument('--unchanged', nargs='+', type=Path, default=[], metavar='FOLDER',
                        help='build folders: when their programs change while this waits or runs, it ends with 5, as another build was tested')
    parser.add_argument('--status', action='store_true')
    options = parser.parse_args(words[:cut])
    os.environ.setdefault('LIBERAFX_WARNINGS_AS_ERRORS', '1')   # as CI: a warning that only CI refuses has made main red (2027-01-03)
    if options.status:
        show_status(options.engine)
        return 0
    commands = split_commands(words[cut + 1:])
    if not options.engine:
        parser.error('Give the lock to take with --engine unreal|unity|godot|compile|check|tests|measure.')
    if not all(commands):
        parser.error('Give the command to run after "--" (and after every "--then").')
    compilers = COMPILERS & {Path(command[0]).stem.lower() for command in commands}
    if compilers and options.engine in (*engine_lock.ENGINES, engine_lock.TESTS):
        parser.error(f"{' and '.join(sorted(compilers))} only compiles: use --engine compile, so that no test of {options.engine} waits for it.")
    if options.engine == engine_lock.CHECK and (len(commands) > 1 or Path(commands[0][0]).stem.lower() != 'dotnet' or commands[0][1:2] != ['build']):
        parser.error('--engine check runs one command, `dotnet build <project> ...`. Everything else goes under --engine compile or tests.')
    if options.unreal_build and options.engine != engine_lock.COMPILE:
        parser.error('--unreal-build goes with --engine compile.')
    before = built(options.unchanged)
    if empty := [str(folder) for folder in options.unchanged if not any(folder in file.parents for file in before)]:
        print(f"Nothing is built in {', '.join(empty)}.", file=sys.stderr)
        return BUILT_AGAIN
    locks, code = engine_lock.EngineLocks(), 0
    purpose, how = options.purpose or ' '.join(commands[0]), {'timeout_minutes': options.timeout_minutes, 'exclusive': options.exclusive}
    try:
        with (locks.compiling(purpose, unreal=options.unreal_build or bool(compilers & UNREAL_BUILDS), **how) if options.engine == engine_lock.COMPILE
              else locks.held(options.engine, purpose, **how)):
            for command in commands:
                if built(options.unchanged) != before:
                    break
                code = check(command, float(os.environ.get('LIBERAFX_CHECK_MINUTES') or CHECK_MINUTES)) if options.engine == engine_lock.CHECK else run(command)
                if code:
                    break
        if built(options.unchanged) != before:
            print(f"{', '.join(map(str, options.unchanged))} was built again meanwhile, so these tests say nothing about the first build.", file=sys.stderr)
            return BUILT_AGAIN
        return code or (quiet.DISTURBED if locks.disturbed else 0)
    except engine_lock.NotQuiet as error:
        print(error, file=sys.stderr)
        return quiet.NOT_STARTED
    except engine_lock.LockTimeout as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
