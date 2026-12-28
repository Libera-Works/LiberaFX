"""Checks what one process does with Tools/liberatools/engine_lock.py: names, slot counts, the record in the file, entering
again, timeouts, what is left behind; and the command Tools/Invoke-WithEngineLock.py. Several processes against each
other: Test-EngineLockSlots.py. Uses a private lock folder."""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from liberatools import engine_lock, files, paths, processes

TOOLS = Path(__file__).resolve().parent
OTHER = [sys.executable, '-c', 'import time; time.sleep(600)']
SHOW = 'import sys; print(sys.argv[1:])'
failures: list[str] = []


def check(condition: bool, message: str) -> None:
    if not condition:
        failures.append(message)


def names(folder: Path) -> list[str]:
    return sorted(file.name for file in folder.glob('*.lock'))


def module(folder: Path, other: subprocess.Popen) -> None:
    said: list[str] = []
    locks = engine_lock.EngineLocks(say=said.append)
    check(engine_lock.resolve_name(' Unity ') == 'unity', 'a name is read whatever its case')
    for wrong in ('blender', 'build-12', 'unity.slot2', '../x'):
        try:
            engine_lock.resolve_name(wrong)
            check(False, f"'{wrong}' is refused")
        except ValueError:
            pass
    os.environ['LIBERAFX_ENGINE_SLOTS'] = 'Unity = 3; godot=0,unreal=x,compile=4'
    counts = [engine_lock.slot_count(name) for name in ('unity', 'godot', 'unreal', 'measure', 'compile', 'unreal-build')]
    check(counts == [3, 1, 1, 1, 4, 1], f'slots come from the variable, nonsense keeps the default ({counts})')
    del os.environ['LIBERAFX_ENGINE_SLOTS']
    check(engine_lock.slot_count('compile') == 2, 'two compiles at a time')
    with locks.compiling('Godot plugin'), engine_lock.EngineLocks(say=said.append).held('godot', 'a run'):
        check(names(folder) == ['compile.lock', 'godot.lock'], f'a compile takes no slot of an engine: {names(folder)}')
    with locks.compiling('Unreal plugin', unreal=True):
        check(names(folder) == ['compile.lock', 'unreal-build.lock'], f'nor does an Unreal build, which has a queue of its own: {names(folder)}')
    check(names(folder) == [], 'both are given back')
    with locks.compiling('Unreal plugin', unreal=True, exclusive=True), locks.compiling('a step', unreal=True), \
            engine_lock.EngineLocks(say=said.append).compiling('another step', unreal=True):
        check(names(folder) == ['compile.lock', 'compile.slot2.lock', 'unreal-build.lock'], f'every compile slot, and steps of the build share them: {names(folder)}')
    check(names(folder) == [] and not list(folder.glob('*.ticket')), f'nothing is left: {sorted(folder.iterdir())}')
    for given, wanted in (('', 'compile=3'), ('unity=1,compile=4', 'unity=1,compile=4,compile=5'), ('compile=8', 'compile=8,compile=8')):
        os.environ['LIBERAFX_ENGINE_SLOTS'] = given
        check(engine_lock.compiles_first()['LIBERAFX_ENGINE_SLOTS'] == wanted, f'one compile slot more than {given!r}: {engine_lock.compiles_first()}')
    del os.environ['LIBERAFX_ENGINE_SLOTS']

    # The record is what older checkouts read.
    check(locks.enter('unity', 'a "purpose" 炎') == os.getpid(), 'enter names the holder')
    record = json.loads((folder / 'unity.lock').read_text(encoding='utf-8'))
    check(list(record) == ['pid', 'processStart', 'purpose', 'user', 'machine', 'started', 'exclusive', 'copy', 'heldSince'], f'the fields of the record: {record}')
    check(record['pid'] == os.getpid() and record['purpose'] == 'a "purpose" 炎' and record['processStart'].endswith('Z') and record['exclusive'] is False,
          f'the record names this process: {record}')
    check(engine_lock.since({'started': 'one', 'heldSince': 'two'}) == 'holding since two, waiting since one' and engine_lock.since({'started': 'one'}) == 'asked at one',
          'both times are told, and what an older copy wrote is not taken for the time it got the lock')
    check([(item['engine'], item['slot']) for item in engine_lock.holders()] == [('unity', 1)], 'holders lists it')
    check(os.environ.get('LIBERAFX_ENGINE_LOCK_OWNER_UNITY') == str(os.getpid()), 'children are told who holds it')
    # Entering again takes nothing more, and only the last exit gives it back.
    locks.enter('unity', 'again')
    check(names(folder) == ['unity.lock'], 'entering again takes no second slot')
    locks.exit('unity')
    check(names(folder) == ['unity.lock'], 'an inner exit keeps the lock')
    locks.exit('unity')
    check(names(folder) == [] and 'LIBERAFX_ENGINE_LOCK_OWNER_UNITY' not in os.environ, 'the outer exit gives it back and clears the variable')
    locks.exit('unity')
    with locks.held('unity', 'all', exclusive=True):
        check(names(folder) == ['unity.lock', 'unity.slot2.lock'], f'exclusive takes every slot and leaves the queue: {names(folder)}')
    check(names(folder) == [], 'and gives every slot back')
    try:
        with locks.held('godot', 'fails'):
            raise KeyError('x')
    except KeyError:
        check(names(folder) == [], 'an error inside gives the lock back')

    # A busy lock: the timeout says so in the words the local CI looks for, and leaves nothing behind.
    engine_lock._sleep = lambda seconds: None
    born = processes.started_at(other.pid)
    foreign = json.dumps({'pid': other.pid, 'processStart': engine_lock._iso(born), 'purpose': 'other job', 'started': 'then'})
    # The memory for a second test run: an Unreal build that runs, or comes next, takes its part first.
    real, needs, build = (processes.machine_memory, processes.memory), engine_lock.NEEDS_GB['tests'], engine_lock.UNREAL_BUILD_GB
    try:
        for file, free, held, wanted in (('', needs, 0, True), ('', needs - 1, 0, False),
                                         ('unreal-build.lock', needs + build - 1, 0, False), ('unreal-build.lock', needs + build, 0, True),
                                         ('unreal-build.lock', needs, build, True), ('unreal-build.lock', needs, build + 9, True), ('unreal-build.lock', needs, build - 1, False),
                                         ('unreal-build.wait.lock', needs + build - 1, 0, False), ('unreal-build.wait.lock', needs + build, 0, True)):
            processes.machine_memory = lambda: processes.MachineMemory(0, 0, 0, free * 2 ** 30)
            processes.memory = lambda pid: held * 2 ** 30 if pid == other.pid else 0
            if file:
                (folder / file).write_text(foreign)
            check(engine_lock.has_room('tests') is wanted, f'{free} GB free, {file or "no Unreal build"} holding {held}: {wanted}')
            (folder / file).unlink() if file else None
        (folder / 'tests.room').write_text('1000000')
        check(not engine_lock.has_room('tests') and engine_lock.has_room('check'), 'tests.room closes the second test slot, and only that')
        (folder / 'tests.room').unlink()
    finally:
        processes.machine_memory, processes.memory = real
    # An Unreal build looks at the memory each time, says what it waits for, and starts after the longest wait.
    room, log, moment = folder / 'unreal-build.room', folder / 'waits.jsonl', [0.0]
    os.environ['LIBERAFX_LOCK_WAIT_LOG'] = str(log)
    now, sleep, engine_lock._now = engine_lock._now, engine_lock._sleep, lambda: moment[0]
    held: list[list[str]] = []

    def later(seconds: float) -> None:
        moment[0] += 70
        held.append(names(folder))
    engine_lock._sleep = later
    room.write_text('1000000')
    for _ in range(2):
        said.clear(), held.clear()
        with locks.compiling('Unreal plugin', unreal=True):
            pass
        check(len(held) >= 17 and not any(held), f'it waited 20 minutes and held nothing: {len(held)} {held[:3]}')
        check('the Unreal build waits for memory, 0 s so far and at most 1200 s, and holds no slot:' in said[0] and 'it needs 1e+06 GB' in said[0]
              and 'the Unreal build waits for memory, 70 s so far' in said[1] and any('still too little for the Unreal build after' in line for line in said), f'it says so: {said}')
    waits = [json.loads(line) for line in log.read_text().splitlines()]
    check([wait['engine'] for wait in waits] == ['memory', 'compile'] * 2 and waits[0]['waitSeconds'] >= 1200, f'the wait for memory has a line of its own: {waits}')
    os.environ['LIBERAFX_MEMORY_WAIT_SECONDS'] = '0'
    held.clear()
    with locks.compiling('Unreal plugin', unreal=True):
        check(not held, '0 seconds: it does not look')
    del os.environ['LIBERAFX_MEMORY_WAIT_SECONDS']
    room.write_text('0')
    engine_lock._now, engine_lock._sleep = now, sleep
    log.unlink()
    (folder / 'unity.lock').write_text(foreign)
    for name, purpose, exclusive, words in (('unity', 'exclusive', True, "Engine lock 'unity' not taken after 0 minutes: held by process"),
                                            ('measure', 'timing', False, 'The measuring lock waited 0 minutes for: unity (process')):
        try:
            locks.enter(name, purpose, exclusive=exclusive, timeout_minutes=0)
            check(False, f'{name} is busy')
        except engine_lock.LockTimeout as error:
            check(words in str(error) and 'other job' in str(error), f'the timeout says who holds it: {error}')
        check(names(folder) == ['unity.lock'], f'a timeout of {name} leaves no slot and no place in the queue: {names(folder)}')
    check(not log.exists(), 'a lock that was not taken writes no wait')
    with locks.held('unity', 'second slot', timeout_minutes=0.5):
        check(names(folder) == ['unity.lock', 'unity.slot2.lock'] and said[-1] == "Engine lock 'unity' taken (slot 2 of 2): second slot", f'the free slot is used: {said[-1]}')
    wait = json.loads(log.read_text())
    check(wait == {'engine': 'unity', 'purpose': 'second slot', 'waitSeconds': wait['waitSeconds']} and wait['waitSeconds'] < 5, f'the wait is logged: {wait}')
    check((folder / 'unity.lock').read_text() == foreign, "another process's lock is not touched")
    del os.environ['LIBERAFX_LOCK_WAIT_LOG']
    # The machine-wide lock of very old scripts holds up every engine.
    (folder / 'unity.lock').rename(folder / 'engine.lock')
    try:
        locks.enter('godot', 'x', timeout_minutes=0)
        check(False, 'the old machine-wide lock holds up every engine')
    except engine_lock.LockTimeout as error:
        check('old machine-wide' in str(error), f'and the message says so: {error}')
    (folder / 'engine.lock').unlink()


def systems() -> None:
    """What can be checked of the other systems' branches from here."""
    fields = processes._linux_stat('42 (a b) c) S 7 42 42 0 -1 4194560 1 2 3 4 5 6 7 8 20 0 1 0 987654 1000 10 18446744073709551615')
    check(fields[0] == 'S' and fields[1] == '7' and fields[19] == '987654', f'state, parent and start in /proc/<pid>/stat: {fields}')
    check(not processes.is_running(0) and not processes.is_running(999999) and processes.is_running(os.getpid()), 'who runs')
    check(os.getpid() in processes.tree(os.getppid()), 'this process is below its parent')


# Build.bat: writes down its -Log, and fails as the real one does while another build has the log (2026-12-23), or in another way.
FAKE_BUILD = """
import pathlib, sys
kind, count = sys.argv[1], pathlib.Path(sys.argv[2])
runs = count.read_text().splitlines() if count.exists() else []
count.write_text('\\n'.join([*runs, str([word for word in sys.argv if word.startswith('-Log=')])]))
print('building')
if kind == 'busy-once' and runs: sys.exit(0)
if kind == 'compile-error': print('a.cpp(3): error C2065'); sys.exit(6)
print('Unhandled exception: IOException: The process cannot access the file because it is being used by another process.')
print('   at System.IO.FileSystem.MoveFile(String sourceFullPath, String destFullPath, Boolean overwrite)')
print('   at EpicGames.Core.' + ('FileReference.Move(FileReference a, FileReference b)' if kind == 'other-file' else 'Log.BackupLogFile(FileReference outputFile)'))
sys.exit(6)
"""


def command(folder: Path) -> None:
    script = [sys.executable, str(TOOLS / 'Invoke-WithEngineLock.py')]

    def invoke(*arguments: str) -> subprocess.CompletedProcess:
        return subprocess.run([*script, *arguments], capture_output=True, text=True, errors='replace')
    python = [sys.executable, '-c']
    result = invoke('--engine', 'godot', '--purpose', 'p', '--', *python, SHOW, 'two words', 'a"b', '--engine', '')
    check(result.returncode == 0 and "['two words', 'a\"b', '--engine', '']" in result.stdout, f'arguments arrive as they were given: {result}')
    result = invoke('--engine', 'godot', '--', *python, 'import sys; sys.exit(7)', '--then', *python, 'print("second ran")')
    check(result.returncode == 7 and 'second ran' not in result.stdout, f'a failed step ends it with its exit code: {result}')
    result = invoke('--engine', 'godot', '--', *python, 'print("first")', '--then', *python, 'print("second")')
    check(result.returncode == 0 and 'first' in result.stdout and 'second' in result.stdout, f'--then runs the next step: {result}')
    lists = 'import pathlib, sys; print(sorted(f.name for f in pathlib.Path(sys.argv[1]).glob("*.lock")))'
    result = invoke('--engine', 'unity', '--exclusive', '--', *script, '--engine', 'unity', '--', *python, lists, str(folder))
    check("['unity.lock', 'unity.slot2.lock']" in result.stdout and 'running under it' in result.stdout,
          f'the command runs under the lock, and a nested one shares it: {result}')
    check(names(folder) == [], 'the lock is free afterwards')
    check(invoke('--engine', 'unity', '--', 'no-such-program-315').returncode == 127, 'a missing program fails')
    check(invoke('--engine', 'unity').returncode == 2 and invoke('--', *python, '0').returncode == 2, 'a command and an engine are needed')
    if processes.WINDOWS:
        result = invoke('--engine', 'godot', '--', *python, 'import ctypes; ctypes.windll.kernel32.ExitProcess(0xC0000005)')
        check(result.returncode == 0xC0000005, f'a crash keeps its code: {result}')
        batch = folder / 'Program Files/Build.bat'
        batch.parent.mkdir()
        batch.write_text('@echo off\r\necho got %1 %~2\r\nexit /b 5\r\n')
        result = invoke('--engine', 'compile', '--', batch.as_posix(), 'Editor', '-Project=G:/a b/c.uproject')
        check(result.returncode == 5 and 'got Editor -Project=G:/a b/c.uproject' in result.stdout, f'a batch file in a folder with spaces: {result}')
        build = folder / 'build.py'
        build.write_text(FAKE_BUILD, encoding='utf-8')
        batch.write_text(f'@"{sys.executable}" "{build}" %*\r\n@exit /b %errorlevel%\r\n')
        for kind, given, code, runs in (('busy-once', [], 0, 2), ('busy', [f'-Log={folder}/a b/Log.txt'], 6, 2), ('compile-error', [], 6, 1), ('other-file', [], 6, 1)):
            count = folder / f'{kind}.txt'
            done = invoke('--engine', 'compile', '--', batch.as_posix(), kind, str(count), *given)
            logs = count.read_text().splitlines()
            check(done.returncode == code and len(logs) == runs and ('a second attempt' in done.stdout) == (runs == 2), f'{kind}: {runs} run(s), exit {code}: {logs} {done}')
            check(len(set(logs)) == 1 and (logs[0] == str(given) if given else logs[0].count('-Log=') == 1 and 'ubt-logs' in logs[0]), f'{kind}: the build has one log of its own: {logs}')
            check(done.stdout.count('building\n') == runs, f'{kind}: all of its output is shown once: {done.stdout}')
        check("'compile' taken (slot 1 of 2) with 'unreal-build'" in result.stdout, f'an Unreal build is known by its program: {result}')
    # The check: one .NET build with a limit of its own.
    (folder / 'check.room').write_text('0')
    fake = folder / 'fake'
    fake.mkdir()
    (fake / 'dotnet.py').write_text('import os, sys, time; print("built with", sys.argv[1:], os.environ.get("MSBUILDDISABLENODEREUSE"), flush=True); time.sleep(60 if "slow" in sys.argv else 0); sys.exit(3 if "red" in sys.argv else 0)')
    dotnet = fake / ('dotnet.cmd' if os.name == 'nt' else 'dotnet')
    dotnet.write_text(f'@"{sys.executable}" "{fake / "dotnet.py"}" %*\r\n@exit /b %errorlevel%\r\n' if os.name == 'nt' else f'#!/bin/sh\nexec "{sys.executable}" "{fake / "dotnet.py"}" "$@"\n')
    dotnet.chmod(0o755)
    result = invoke('--engine', 'check', '--', str(dotnet), 'build', 'a.csproj', '-m:16', '-maxcpucount', '-o', 'x')
    check(result.returncode == 0 and "built with ['build', 'a.csproj', '-o', 'x', '-m:4'] 1" in result.stdout and "Engine lock 'check' taken" in result.stdout, f'a check builds with 4 processes: {result}')
    check(invoke('--engine', 'check', '--', str(dotnet), 'build', 'red').returncode == 3, 'a red build is red')
    os.environ['LIBERAFX_CHECK_MINUTES'] = '0.05'
    result = invoke('--engine', 'check', '--', str(dotnet), 'build', 'slow')
    del os.environ['LIBERAFX_CHECK_MINUTES']
    check(result.returncode == 6 and 'ended after 0.05 minutes' in result.stderr and names(folder) == [], f'a long one is ended: {result}')
    for wrong in ([str(dotnet), 'test'], [*python, 'print(1)'], ['cmake', '--build', 'x'], [str(dotnet), 'build', 'a', '--then', str(dotnet), 'build', 'b']):
        check(invoke('--engine', 'check', '--', *wrong).returncode == 2, f'only one build is a check: {wrong}')
    # A script that takes the locks of an Unreal build itself: with an older copy it asks for one after the other.
    step = f'''import os, sys; sys.path.insert(0, {str(Path(__file__).parent)!r}); from liberatools import engine_lock
locks = engine_lock.EngineLocks()
with locks.held('unreal-build', 'old'), locks.held('compile', 'old'): print(sorted(p.name for p in engine_lock.lock_files()))'''
    result = invoke('--engine', 'compile', '--unreal-build', '--', *python, step)
    check(result.returncode == 0 and "['compile.lock', 'unreal-build.lock']" in result.stdout and result.stdout.count('running under it') == 2, f'the script runs under both locks: {result}')
    check(invoke('--engine', 'tests', '--unreal-build', '--', *python, '').returncode == 2, '--unreal-build is for a compile')
    # Who holds unreal-build with no compile slot blocks every Unreal build for nothing.
    record = json.dumps({'pid': os.getpid(), 'purpose': 'old build', 'started': 'then'})
    (folder / 'unreal-build.lock').write_text(record)
    os.utime(folder / 'unreal-build.lock', (time.time() - 20 * 60 - 5,) * 2)
    check(f"process {os.getpid()} holds 'unreal-build' but has no compile slot, for 20 min" in invoke('--status').stdout, '--status warns of it')
    (folder / 'compile.lock').write_text(record)
    check('WARNING' not in invoke('--status').stdout, 'with a compile slot there is no warning')
    for name in ('unreal-build.lock', 'compile.lock'):
        (folder / name).unlink()
    # A script under 'compile' builds and then asks for 'tests'.
    tree = folder / 'tree'
    tree.mkdir()
    lists_after = [*python, lists, str(folder)]
    result = invoke('--engine', 'compile', '--', *script, '--engine', 'tests', '--', *lists_after)
    check(result.returncode == 0 and "['tests.lock']" in result.stdout, f'the tests run without the compile slot of their job: {result}')
    result = invoke('--engine', 'tests', '--unchanged', str(tree), '--', *python, 'print("ran")')
    check(result.returncode == 5 and 'Nothing is built' in result.stderr and 'ran' not in result.stdout, f'without a build no test starts: {result}')
    (tree / 'a.dll').write_text('1')
    result = invoke('--engine', 'tests', '--unchanged', str(tree), '--', *lists_after)
    check(result.returncode == 0, f'the build is as it was: {result}')
    result = invoke('--engine', 'tests', '--unchanged', str(tree), '--', *python, f'open({str(tree / "a.dll")!r}, "w").write("22")', '--then', *python, 'print("ran")')
    check(result.returncode == 5 and 'built again' in result.stderr and 'ran' not in result.stdout, f'another build in the same folder is noticed: {result}')
    result = invoke('--engine', 'tests', '--unchanged', str(tree), '--', *python, 'import sys; sys.exit(7)')
    check(result.returncode == 7 and names(folder) == [], f'red tests are red, and nothing is held: {result}')
    for engine, program in (('godot', 'cmake'), ('tests', 'cmake'), ('unreal', 'C:/UE_5.9/Engine/Build/BatchFiles/RunUAT.bat')):
        result = invoke('--engine', engine, '--', *python, '0', '--then', program, '--version')
        check(result.returncode == 2 and 'use --engine compile' in result.stderr, f'a compile under the lock of {engine} is refused: {result}')
    with engine_lock.EngineLocks(say=lambda text: None).held('godot', 'status test'):
        lines = invoke('--status').stdout.splitlines()
    lines = [line for line in lines if 'in no queue' not in line]   # the machine's real jobs, which know nothing of this folder
    check(any(f'with the lock of {TOOLS.parent})' in line for line in lines), f'and the copy that a job uses: {lines}')
    check(len(lines) == 8 and any(f"'godot' slot 1/1 is held by process {os.getpid()}: status test" in line for line in lines) and
          any("'unity' is free, 2 slot(s)" in line for line in lines), f'--status shows who holds what: {lines}')
    # Copies of before the tickets cannot be asked; their command is known by its name.
    old = folder / 'old/Invoke-WithEngineLock.py'
    old.parent.mkdir()
    old.write_text('import time; time.sleep(600)', encoding='utf-8')
    waiter = subprocess.Popen([sys.executable, str(old), '--engine', 'godot', '--purpose', 'a script\nof two lines ' + 'x' * 500, '--', 'secret'], **processes.hidden_window())
    try:
        lines, until = [], time.monotonic() + 30   # a process that has just begun may not be seen yet (#594)
        while not lines and time.monotonic() < until:
            text = invoke('--status').stdout.splitlines()
            lines = [line for line in text if str(old) in line]
    finally:
        waiter.kill()
        waiter.wait()
    check(len(lines) == 1 and 'in no queue' in lines[0] and f'process {waiter.pid}: ' in lines[0] and 'secret' not in lines[0], f'--status names a waiter without a ticket: {lines}')
    check('a script of two lines x' in lines[0] and lines[0].endswith(' ...') and not any(line.startswith('of two lines') for line in text),
          f'in one line, cut when it is long: {text}')


def main() -> int:
    for variable in [name for name in os.environ if name.upper().startswith(('LIBERAFX_ENGINE_LOCK_', 'LIBERAFX_ENGINE_SLOTS', 'LIBERAFX_LOCK_', 'LIBERAFX_MEASURE_', engine_lock.FIRST))]:
        del os.environ[variable]
    folder = Path(tempfile.mkdtemp(prefix='liberafx-lock-', dir=paths.scratch_root()))
    os.environ.pop('LIBERAFX_MEMORY_WAIT_SECONDS', None)
    (folder / 'unreal-build.room').write_text('0')   # nothing here depends on the memory of this machine
    # Other people's engines are Test-QuietMachine.py's subject.
    os.environ |= {'LIBERAFX_LOCK_DIR': str(folder), 'LIBERAFX_MEASURE_PROGRAMS': 'none', 'LIBERAFX_MEASURE_SAMPLE_SECONDS': '0.1'}
    other = subprocess.Popen(OTHER, **processes.hidden_window())
    try:
        systems()
        module(folder, other)
        command(folder)
    finally:
        other.kill()
        other.wait()
        files.remove_tree(folder, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if failures:
        return 1
    print('OK: the engine lock of one process, and commands that run under it.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
