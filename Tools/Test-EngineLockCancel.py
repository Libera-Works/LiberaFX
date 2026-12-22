"""Checks stop_waiters (Tools/liberatools/engine_lock.py), which Select-Tests uses to cancel its parallel engine children once
the run has failed (#238).

Uses a private lock folder, so it never touches the machine's real engine locks. Starts:
- a holder that takes the 'unity' lock and sleeps;
- a waiter (with a child process of its own) that asks for 'unity' and waits;
- a runner that takes the 'godot' lock and sleeps (an engine job already running).
stop_waiters on the waiter and the runner must stop the waiter's whole tree, leave the runner alone, and leave the holder's lock
in place; a waiter must never have created a lock file."""
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from liberatools import engine_lock, files, paths, processes

SLEEPS = [sys.executable, '-c', 'import time; time.sleep(600)']
HOLDS = '''
import subprocess, sys, time
from liberatools import engine_lock
if sys.argv[3:]: subprocess.Popen(sys.argv[3:])
engine_lock.EngineLocks().enter(sys.argv[1], sys.argv[2])
time.sleep(600)'''


def wait_for(condition, what: str) -> None:
    deadline = time.monotonic() + 60
    while not condition():
        if time.monotonic() > deadline:
            raise TimeoutError(f'Timed out waiting for {what}.')
        time.sleep(0.2)


def main() -> int:
    folder = Path(tempfile.mkdtemp(prefix='liberafx-lock-cancel-', dir=paths.scratch_root()))
    os.environ['LIBERAFX_LOCK_DIR'] = str(folder)
    os.environ.pop(engine_lock.FIRST, None)
    os.environ.pop('LIBERAFX_LOCK_WAIT_LOG', None)   # the test's waits are not the run's lock waits
    os.environ['LIBERAFX_ENGINE_SLOTS'] = 'unity=1,unreal=1,godot=1'   # one Unity slot, so the second Unity job waits (#269)
    os.environ['PYTHONPATH'] = str(Path(__file__).resolve().parent)
    started: list[subprocess.Popen] = []

    def start(*arguments: str) -> subprocess.Popen:
        started.append(subprocess.Popen([sys.executable, '-c', HOLDS, *arguments], stdout=subprocess.DEVNULL, **processes.hidden_window()))
        return started[-1]
    failures = []
    trees: dict[int, float | None] = {}
    try:
        holder = start('unity', 'test holder')
        wait_for(lambda: engine_lock.holders('unity'), 'the holder to take the unity lock')
        # The waiter starts a child first (like a runner script under a Select-Tests child), then waits for unity.
        waiter = start('unity', 'test waiter', *SLEEPS)
        runner = start('godot', 'test runner')
        wait_for(lambda: engine_lock.holders('godot'), 'the runner to take the godot lock')
        wait_for(lambda: len(processes.tree(waiter.pid)) > 1, 'the waiter to start its child')
        trees = {pid: processes.start_time(pid) for pid in processes.tree(waiter.pid)}
        time.sleep(2)
        files_before = sorted(file.name for file in engine_lock.lock_files())

        stopped = engine_lock.stop_waiters([waiter.pid, runner.pid])
        # Stopped processes take a moment to end, longer on a busy machine (#292). One that was missed sleeps for 600 s.
        left = [pid for pid in list(trees)[1:] if not processes.wait_gone(pid, 60)]
        if stopped != [waiter.pid]:
            failures.append(f'Stopped were {stopped}, not only the waiter {waiter.pid} (the runner {runner.pid} holds the godot lock).')
        try:
            waiter.wait(60)
        except subprocess.TimeoutExpired:
            failures.append('The waiter is still running.')
        if left:
            failures.append(f"The waiter's child is still running ({left}).")
        if runner.poll() is not None:
            failures.append('The runner exited.')
        if holder.poll() is not None:
            failures.append('The holder exited.')
        if [item['pid'] for item in engine_lock.holders('unity')] != [holder.pid]:
            failures.append('The unity lock changed hands.')
        if files_before != ['godot.lock', 'unity.lock']:
            failures.append(f'There were other lock files than those of the two holders: {files_before}')
    finally:
        for pid, since in trees.items():
            processes.stop(pid, since)
        for process in started:
            process.kill()
            process.wait()
        files.remove_tree(folder, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if failures:
        return 1
    print('OK: a run that failed stops only the children still waiting for an engine lock.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
