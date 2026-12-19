"""Runs any heavy engine command (Unreal Build.bat / UnrealEditor-Cmd, Unity -batchmode, Godot, CMake for an engine plugin)
while holding a slot of that engine's machine-wide lock (Unity 2 slots, Unreal and Godot 1, #269).

  python Tools/Invoke-WithEngineLock.py --engine unreal --purpose "UE 5.9 build for #153" -- "C:/Program Files/Epic Games/UE_5.9/Engine/Build/BatchFiles/Build.bat" MyProject28Editor Win64 Development G:/.../MyProject28.uproject
  python Tools/Invoke-WithEngineLock.py --engine godot --purpose "GDExtension" -- cmake -S src -B build --then cmake --build build
  python Tools/Invoke-WithEngineLock.py --engine measure --purpose "VM baseline" -- python Tools/Measure-VmBaseline.py --output-directory <new folder>
  python Tools/Invoke-WithEngineLock.py --status     # who holds each engine's slots and the measuring lock now

The command is an argument list, never a shell text. --then starts another command under the same lock when the one before
ended with 0. The exit code is that of the last command that ran. --exclusive takes every slot. --engine measure takes the
quiet-machine lock for timings: it waits until no other engine or build job runs and keeps new ones out while the command
runs. If running jobs have not ended after LIBERAFX_MEASURE_DRAIN_MINUTES (default 5), it gives the lock back so queued
jobs run, and tries again later. An engine, or a compiler at work, that asked for no lock is waited for as well, for
LIBERAFX_MEASURE_STRAY_MINUTES (default 5); then nothing is measured (exit code 75). One that is there when the command has
ended makes the exit code 76: do not trust the numbers. The load of the machine before and after is printed. Where the locks live and how stale ones are removed: Tools/liberatools/engine_lock.py."""
import argparse
import os
import shutil
import subprocess
import sys

from liberatools import engine_lock, processes, quiet


def show_status(engine: str) -> None:
    for name in [engine] if engine else [*engine_lock.ENGINES, 'measure']:
        slots = engine_lock.slot_count(name)
        found = engine_lock.holders(name)
        for holder in found:
            print(f"Engine lock '{name}' slot {holder['slot']}/{slots} is held by process {holder['pid']}: "
                  f"{holder.get('purpose')} (since {holder.get('started')})")
        if not found:
            print(f"Engine lock '{name}' is free, {slots} slot(s) ({engine_lock.lock_folder()}).")


def split_commands(words: list[str]) -> list[list[str]]:
    commands: list[list[str]] = [[]]
    for word in words:
        if word == '--then':
            commands.append([])
        else:
            commands[-1].append(word)
    return commands


def run(command: list[str]) -> int:
    program = shutil.which(command[0])
    if not program:
        print(f'There is no program {command[0]}.', file=sys.stderr)
        return 127
    return subprocess.run([os.path.abspath(program), *command[1:]]).returncode


def main() -> int:
    # Whatever stands after "--" belongs to the command, also what looks like an option of this script.
    words = sys.argv[1:]
    cut = words.index('--') if '--' in words else len(words)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', choices=[*engine_lock.ENGINES, 'measure'], default='')
    parser.add_argument('--purpose', default='')
    parser.add_argument('--timeout-minutes', type=float, default=240)
    parser.add_argument('--exclusive', action='store_true')
    parser.add_argument('--status', action='store_true')
    options = parser.parse_args(words[:cut])
    if options.status:
        show_status(options.engine)
        return 0
    commands = split_commands(words[cut + 1:])
    if not options.engine:
        parser.error('Give the engine whose lock to take with --engine unreal|unity|godot|measure.')
    if not all(commands):
        parser.error('Give the command to run after "--" (and after every "--then").')
    locks, code = engine_lock.EngineLocks(), 0
    try:
        with locks.held(options.engine, options.purpose or ' '.join(commands[0]),
                        timeout_minutes=options.timeout_minutes, exclusive=options.exclusive):
            for command in commands:
                code = run(command)
                if code:
                    break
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
