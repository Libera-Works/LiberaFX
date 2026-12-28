"""Checks that a timing does not run beside an engine nobody knows of (Tools/liberatools/quiet.py), and that a runner that is
killed leaves none. The engine is a copy of Python under another name; the lock folder is private."""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from unittest import mock

from liberatools import engine_lock, files, paths, processes, quiet

TOOLS = Path(__file__).resolve().parent
SCRIPTS = paths.REPOSITORY / '.agents/skills/liberafx-local-test-suites/scripts'
LOCK = [sys.executable, str(TOOLS / 'Invoke-WithEngineLock.py'), '--engine', 'measure', '--purpose', 'test', '--']
# What takes an engine lock and starts engines. The Unreal packaging: Test-UnrealShippedPlugin.py.
RUNNERS = [SCRIPTS / 'run-godot-smokes.py', SCRIPTS / 'run-unity-verifications.py', SCRIPTS / 'run-ue-tests.py', SCRIPTS / 'run-dotnet-suites.py',
           SCRIPTS / 'stage-unity.py', TOOLS / 'Select-Tests.py', TOOLS / 'Invoke-WithEngineLock.py', TOOLS / 'Measure-VmBaseline.py',
           TOOLS / 'Benchmarks/Measure-ParticleCommit.py', TOOLS / 'Benchmarks/Run-UnityFountainComparison.py',
           paths.REPOSITORY / 'Plugins/Godot/Tests/RunGpuCanonical.py']
SLEEP = 'import time; time.sleep(120)'
failures: list[str] = []
made: dict[int, float | None] = {}   # with the start time: at the end most of these ids are free again, or somebody else's


def check(condition, message: str) -> None:
    if not condition:
        failures.append(message)


def program(folder: Path, name: str) -> str:
    """Python as a program of this name."""
    source = Path(getattr(sys, '_base_executable', sys.executable)).resolve()
    target = folder / processes.program_name(name)
    shutil.copy(source, target)
    for library in source.parent.glob('*.dll'):
        shutil.copy(library, folder)
    return str(target)


def start(*command: str) -> subprocess.Popen:
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **processes.hidden_window())
    made[process.pid] = processes.start_time(process.pid)
    return process


def measure(*command: str, **variables: str) -> tuple[int, str]:
    done = subprocess.run([*LOCK, *command], capture_output=True, text=True, encoding='utf-8', errors='replace',
                          env={**os.environ, 'PYTHONIOENCODING': 'utf-8', **variables})
    return done.returncode, done.stdout + done.stderr


def strays(engine: str, folder: Path) -> None:
    process = start(engine, '-c', SLEEP, '--path', 'C:/my projects/Smokes')
    found = [stray for stray in quiet.strays(set()) if stray.pid == process.pid]
    check(len(found) == 1, f'the engine is found: {found}')
    if found:
        check(re.search(rf'FakeEngine.* \(process {process.pid}, since \d{{4}}-\d\d-\d\d .*, parent {os.getpid()} .*\): C:/my', str(found[0])), f'it is described: {found[0]}')
    check(not quiet.strays({os.getpid()}), 'what a lock holder started is none')

    ran = folder / 'ran'
    code, text = measure(sys.executable, '-c', f'open({str(ran)!r}, "w")', LIBERAFX_MEASURE_STRAY_MINUTES='0')
    check(code == quiet.NOT_STARTED and not ran.exists(), f'nothing is measured beside it ({code}): {text}')
    check(f'process {process.pid}' in text and 'not quiet' in text, f'and it is named: {text}')
    check(process.poll() is None, 'it is never ended')
    check(not list(engine_lock.lock_folder().glob('*.lock')), 'the lock is free again')
    # It ends while the measurement waits.
    waiting = subprocess.Popen([*LOCK, sys.executable, '-c', f'open({str(ran)!r}, "w")'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8')
    for line in waiting.stdout:
        if 'waiting for it to end' in line:
            process.kill()
            process.wait()
            break
    text = waiting.communicate(timeout=60)[0]
    check(waiting.returncode == 0 and ran.exists() and 'the machine is quiet' in text, f'it runs once the engine has ended: {text}')
    check(text.count('The rest of the machine') == 2, f'the load is told before and after: {text}')


def disturbed(engine: str, folder: Path) -> None:
    """An engine that the measured command itself leaves behind."""
    ids = folder / 'left'
    leave = ('import pathlib, subprocess, sys; none = subprocess.DEVNULL\n'
             'pathlib.Path(sys.argv[1]).write_text(str(subprocess.Popen(sys.argv[3:], stdin=none, stdout=none, stderr=none).pid)); sys.exit(int(sys.argv[2]))')
    for own, expected in (('0', quiet.DISTURBED), ('7', 7)):
        code, text = measure(sys.executable, '-c', leave, str(ids), own, engine, '-c', SLEEP)
        pid = int(ids.read_text())
        made[pid] = processes.start_time(pid)
        check(code == expected, f'a command that ends with {own} beside an engine gives {expected}, not {code}: {text}')
        check('NOT QUIET' in text and f'process {pid}' in text, f'the engine is named: {text}')
        check(processes.is_running(pid), 'it is never ended')
        processes.stop(pid, made[pid])
        processes.wait_gone(pid, 5)
    check(measure(sys.executable, '-c', 'pass')[0] == 0, 'a quiet measurement ends with 0')


def compilers(engine: str) -> None:
    """A build server without work is no disturbance."""
    kept, only = quiet.COMPILERS, os.environ.pop('LIBERAFX_MEASURE_PROGRAMS')
    quiet.COMPILERS = only
    try:
        idle, busy = start(engine, '-c', SLEEP), start(engine, '-c', 'while True: pass')
        time.sleep(1)
        found = {stray.pid for stray in quiet.strays(set())}
        check(busy.pid in found and idle.pid not in found, f'only the one at work counts: {found}, idle {idle.pid}, busy {busy.pid}')
        load = quiet.load(1)
        check(load.cpu >= 0.5 * 100 / (os.cpu_count() or 1) and load.cpu <= 100.5, f'its load is seen: {load}')
        check(load.gpu is None or 0 <= load.gpu <= 101, f'the GPU load is a percentage: {load}')
        for process in (idle, busy):
            process.kill()
            process.wait()
    finally:
        quiet.COMPILERS = kept
        os.environ['LIBERAFX_MEASURE_PROGRAMS'] = only
    check(quiet.Load(6, 0, []).high and quiet.Load(0, 6, []).high and not quiet.Load(1, None, []).high, 'the limits')


# The real script, up to where it reads its options: there it starts an engine that starts a helper, and a server others share.
RUN = '''
import argparse, json, os, pathlib, runpy, subprocess, sys, time
script, tools, ids, engine, server, sleep = sys.argv[1:]
def go(*_, **__):
    quiet = dict(stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    helper = f"import subprocess, sys, pathlib; p = subprocess.Popen([sys.executable, '-c', {sleep!r}]); pathlib.Path({ids + '.helper'!r}).write_text(str(p.pid)); p.wait()"
    started = [subprocess.Popen([engine, '-c', helper], **quiet).pid, subprocess.Popen([server, '-c', sleep], **quiet).pid]
    while not (pathlib.Path(ids + '.helper').exists() and pathlib.Path(ids + '.helper').read_text()): time.sleep(0.05)
    pathlib.Path(ids + '.new').write_text(json.dumps([*started, int(pathlib.Path(ids + '.helper').read_text())]))
    os.rename(ids + '.new', ids)
    time.sleep(120)
sys.path[:0] = [os.path.dirname(script), tools]
from liberatools import engine_run
argparse.ArgumentParser.parse_args = engine_run.open_output = go
sys.argv = [script]
runpy.run_path(script, run_name='__main__')
'''


def killed_runners(engine: str, server: str, folder: Path) -> None:
    for script in RUNNERS:
        ids = folder / script.stem
        run = subprocess.Popen([sys.executable, '-c', RUN, str(script), str(TOOLS), str(ids), engine, server, SLEEP], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        deadline = time.monotonic() + 30
        while not ids.exists() and run.poll() is None and time.monotonic() < deadline:
            time.sleep(0.05)
        started = json.loads(files.read_text(ids)) if ids.exists() else []
        made.update((pid, processes.start_time(pid)) for pid in started)   # now, while they all run
        run.terminate()   # on Windows at once, with no chance to clean up
        said = run.communicate(timeout=30)[1].decode(errors='replace')
        if not started:
            failures.append(f'{script.name} did not get to its options: {said[-600:]}')
            continue
        main, shared, helper = started
        if processes.WINDOWS:   # elsewhere only what waits for a child can stop it, and this one waits for nothing
            check(processes.wait_gone(main, 5) and processes.wait_gone(helper, 5), f'{script.name}, killed, leaves its engine running')
            check(processes.is_running(shared), f'{script.name}, killed, takes a server along that others use')
        for pid in (main, helper, shared):
            processes.stop(pid, made[pid])


def only_the_right_one(engine: str) -> None:
    """An id that was kept for later may belong to somebody else by then: that one is left alone."""
    process = start(engine, '-c', SLEEP)
    born = made[process.pid]
    for since in (None, 0.0, born - 3, born + 3):
        processes.stop(process.pid, since)
    check(process.poll() is None, 'a process that started at another time is not ended')
    before = processes.start_time(os.getpid()) - 60   # not from the child: this script may be older than a minute by now
    with mock.patch.object(processes, 'start_time', lambda pid, real=processes.start_time: before if pid == process.pid else real(pid)):
        check(process.pid not in processes.tree(os.getpid()), 'a process older than its parent is not its child')
    # The id of the child goes to a process of somebody else while the tree is read.
    name = '_windows_list' if processes.WINDOWS else '_mac_list' if processes.MAC else '_linux_list'
    real, calls = getattr(processes, name), []

    def listed() -> dict:
        calls.append(1)
        return real() if len(calls) == 1 else real() | {process.pid: (1, 'somebody else')}
    with mock.patch.object(processes, name, listed):
        check(process.pid not in processes.tree(os.getpid()), 'an id that changes hands meanwhile is not a child')
    check(process.pid in processes.tree(os.getpid()), 'a child is found')
    if processes.WINDOWS:
        outsider_stays(process)
    processes.stop(process.pid, born)
    check(processes.wait_gone(process.pid, 5), 'the right one is ended')
    check(process.pid not in processes.tree(process.pid)[1:], 'an ended process has no children')
    process.wait()


def outsider_stays(process: subprocess.Popen) -> None:
    """The guard of a killed runner is told the id of a process that is not in its job."""
    api = processes._job_api()
    job = api.CreateJobObjectW(None, None)
    check(not processes._held_members(api, job, [process.pid]), 'a process outside the job is not held, so not ended')
    api.AssignProcessToJobObject(job, int(process._handle))
    held = processes._held_members(api, job, [process.pid])
    check(list(held) == [process.pid], 'one inside is')
    for handle in (*held.values(), job):
        api.CloseHandle(handle)


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix='quiet-', dir=paths.scratch_root())).resolve()
    for name in [name for name in os.environ if name.startswith(('LIBERAFX_ENGINE_LOCK_OWNER', 'LIBERAFX_MEASURE_'))]:
        del os.environ[name]
    name = f'FakeEngine{os.getpid()}'   # its own: the same check may run in another worktree at this moment
    os.environ |= {'LIBERAFX_LOCK_DIR': str(work / 'locks'), 'LIBERAFX_MEASURE_PROGRAMS': name.lower(), 'LIBERAFX_MEASURE_SAMPLE_SECONDS': '0.5',
                   'PYTHONHOME': sys.base_prefix}
    (work / 'locks').mkdir()
    try:
        engine, server = program(work, name), program(work, 'zenserver')
        strays(engine, work)
        disturbed(engine, work)
        compilers(engine)
        only_the_right_one(engine)
        killed_runners(engine, server, work)
    finally:
        for pid, since in made.items():
            processes.stop(pid, since)
        for pid, since in made.items():
            while since and processes.start_time(pid) == since:
                time.sleep(0.1)
        files.remove_tree(work, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    print('A measurement notices engines outside the locks, and a killed runner leaves none.' if not failures else f'{len(failures)} check(s) failed.')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
