"""Checks Tools/liberatools/unreal_ship_build.py without an engine: what is written again between two builds, which commands run,
what a failure says, and what is left behind."""
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from liberatools import engine_run, files, processes, unreal_ship_build
from liberatools.packaging import PLUGIN, Engine, PackagingFailed, unreal_platform

failures = []


def check(condition, message: str) -> None:
    if not condition:
        failures.append(message)


def write(root: Path, texts: dict[str, str]) -> None:
    for name, text in texts.items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_text(text, encoding='utf-8')


def only_changed_files_are_written(folder: Path) -> None:
    staged, plugin = folder / 'staged', folder / 'plugin'
    write(staged, {'Source/a.cpp': 'a', 'Source/b.cpp': 'b2', 'Source/New/Intermediate/n.cpp': 'n', 'P.uplugin': '{}'})
    write(plugin, {'Source/a.cpp': 'a', 'Source/b.cpp': 'b1', 'Source/gone.cpp': 'old', 'Binaries/x.dll': 'x', 'Intermediate/o.obj': 'o', 'P.uplugin': '{}'})
    for file in plugin.rglob('*.cpp'):
        os.utime(file, (1000, 1000))
    changed = unreal_ship_build.bring_up_to_date(staged, plugin)
    there = {file.relative_to(plugin).as_posix() for file in plugin.rglob('*') if file.is_file()}
    check(changed == 3, f'{changed} files changed, not 3 (b.cpp, gone.cpp, n.cpp)')
    check(there == {'Source/a.cpp', 'Source/b.cpp', 'Source/New/Intermediate/n.cpp', 'P.uplugin', 'Binaries/x.dll', 'Intermediate/o.obj'}, f'the plugin has {sorted(there)}')
    check((plugin / 'Source/a.cpp').stat().st_mtime == 1000, 'An unchanged source got a new time: everything would compile again.')
    check((plugin / 'Source/b.cpp').stat().st_mtime > 1000 and (plugin / 'Source/b.cpp').read_text() == 'b2', 'A changed source is not newer.')


def commands_and_failures(folder: Path) -> None:
    """The release's script and the build tool are put in place by small programs."""
    commands: list[list[str]] = []
    programs = {'stage': '', 'build': ''}   # what they run after their usual work

    def start(command: list[str], **options) -> subprocess.Popen:
        commands.append(command)
        script = programs['build']
        if 'Build-UnrealBinaryPlugin.py' in ' '.join(command):
            place = Path(command[command.index('--output-directory') + 1]) / 'UE5.9' / PLUGIN
            script = f'import pathlib; p = pathlib.Path({str(place)!r}); (p / "Source/M").mkdir(parents=True); (p / "a.cpp").write_text("a"); (p / "Source/M/M.Build.cs").write_text("m")\n' + programs['stage']
        return subprocess.Popen([sys.executable, '-c', script], **options)

    def build(how=unreal_ship_build.build_warm, place: Path = folder / 'w') -> str:
        """What the failure says, '' when it passes."""
        commands.clear()
        try:
            how(engine, place, folder / 'logs')
            return ''
        except PackagingFailed as error:
            return str(error)
    kept, engine_run.start = engine_run.start, start
    longest, unreal_ship_build.LONGEST_BELOW = unreal_ship_build.LONGEST_BELOW, 0   # the folder for temporary files can be deep itself
    try:
        write(folder / 'UE', {'Engine/Build/Build.version': '{"MajorVersion": 5, "MinorVersion": 9}'})
        engine, output = Engine.at(folder / 'UE'), folder / 'w'
        built = f'w/p/Plugins/{PLUGIN}/Intermediate/Build/Win64/x64/UnrealGame'
        with_preview = 'x libera_live_preview_create'
        check('did not write which objects' in build(), 'A build without the lists of the build tool passes.')
        objects = {'Development': '{"OutputFiles": ["a.cpp.obj"]}', 'Shipping': '{"OutputFiles": ["a.cpp.obj", "Module.M.1.cpp.obj"]}'}
        write(folder, {f'{built}/{configuration}/M/M.precompiled': text for configuration, text in objects.items()})
        write(folder, {f'{built}/{configuration}/M/{name}': 'other' for configuration in objects for name in ('a.cpp.obj', 'Module.M.1.cpp.obj')})
        check('or this check does not find it' in build(), 'A development game without the live preview passes.')
        write(folder, {f'{built}/Development/M/a.cpp.obj': with_preview, f'{built}/Shipping/M/Module.M.1.cpp.obj': with_preview})
        check('contains the live preview: Module.M.1.cpp.obj' in build(), 'A shipping game with the live preview passes.')
        # What an older build left: an object that is in no list, and a module that is gone.
        write(folder, {f'{built}/Shipping/M/Module.M.1.cpp.obj': 'other', f'{built}/Shipping/M/gone.cpp.obj': with_preview,
                       f'{built}/Shipping/Gone/Gone.precompiled': objects['Development'], f'{built}/Shipping/Gone/a.cpp.obj': with_preview})
        said = build()
        check(said == '', f'A build that passes fails: {said}')
        text = ' '.join(commands[-1])
        for target in ('UnrealEditor {} Development', 'UnrealGame {} Development', 'UnrealGame {} Shipping'):
            check(f'-Target={target.format(unreal_platform())} -Project=' in text, f'{target} is not built: {text}')
        check('-MaxParallelActions=' in text, f'The build may take all the memory: {text}')
        check('--dry-run' in commands[0] and '--engine-version 5.9' in ' '.join(commands[0]), f'The staging is called as {commands[0]}.')
        check(not (output / 's').exists() and (output / f'p/Plugins/{PLUGIN}/a.cpp').exists(), 'The staging stays, or the project does not.')
        check('-DisableUnity' not in text, 'The everyday build compiles each file alone.')
        single = lambda *where: unreal_ship_build.build_warm(*where, unreal_ship_build.SINGLE_FILES)
        said = build(single)
        check(said == '' and all(option in commands[-1] for option in unreal_ship_build.SINGLE_FILES), f'Single files: {said} {commands[-1]}')
        check(unreal_ship_build.default_place(True) != unreal_ship_build.default_place(), 'Both ways build in one project: each would compile everything again.')
        programs['build'] = 'print("x.cpp(3): error C2065: it is not declared"); raise SystemExit(6)'
        said = build()
        check('error C2065' in said and 'exit 6' in said and str(folder / 'logs/build.log') in said, f'A failed build says: {said}')
        check(len(commands) == 2 and f"-Log={folder / 'logs/build-tool/Log.txt'}" in commands[-1], f'The build tool has no log of its own, or a failed build runs again: {commands[1:]}')
        programs['build'] = 'print("Unhandled exception: IOException: in use\\n   at EpicGames.Core.Log.BackupLogFile(FileReference outputFile)"); raise SystemExit(6)'
        check('exit 6' in build() and len(commands) == 3, f'A build whose log was in use runs {len(commands) - 1} times, not twice.')
        programs['build'] = 'print("[267 characters] G:/deep/x.obj"); raise SystemExit(6)' + chr(10) * 30
        check('[267 characters] G:/deep/x.obj' in build(), 'A path the build tool finds too long is not shown.')
        programs['stage'] = 'print("Sources are missing"); raise SystemExit(1)'
        said = build()
        check('Sources are missing' in said and len(commands) == 1 and not (output / 's').exists(), f'A failed staging says: {said}')
        programs['stage'] = ''
        check(build(unreal_ship_build.build_clean) == '' and not (output / 'c5.9').exists(), 'The clean build fails or leaves its folder.')
        check('--dry-run' not in commands[0] and '--unreal-engine-root' in commands[0], f'The clean build is called as {commands[0]}.')
        unreal_ship_build.LONGEST_BELOW = longest
        if sys.platform == 'win32':
            said = build(place=folder / ('long' * 20))
            check('too long' in said and not commands, f'A path that is too long says: {said}')
        try:
            Engine.at(folder)
            failures.append('A folder without an engine is accepted.')
        except PackagingFailed:
            pass
    finally:
        engine_run.start, unreal_ship_build.LONGEST_BELOW = kept, longest


# A run that is cancelled during its build. The build is a child with a child of its own; their ids go to a file.
CANCELLED = """
import pathlib, subprocess, sys
sys.path.insert(0, sys.argv[1])
from liberatools import engine_lock, processes, unreal_ship_build
child = "import os, pathlib, subprocess, sys, time; p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)']); f = pathlib.Path(sys.argv[1]); f.with_suffix('.new').write_text(f'{os.getpid()} {p.pid}'); f.with_suffix('.new').rename(f); time.sleep(60)"
def watch():
    if sys.argv[3] == 'interrupted' and pathlib.Path(sys.argv[2]).exists(): raise KeyboardInterrupt
wait = unreal_ship_build.engine_run.wait
unreal_ship_build.engine_run.wait = lambda process, seconds: wait(process, seconds, watch)
with processes.children_end_with_me(), engine_lock.EngineLocks().compiling('a build that is cancelled', unreal=True):
    unreal_ship_build._run([sys.executable, '-c', child, sys.argv[2]], pathlib.Path(sys.argv[2] + '.log'), 'It failed')
"""


def cancelled(folder: Path) -> None:
    """However the run ends, its build does not go on without the lock."""
    folder.mkdir()
    for how in ('interrupted', 'ended'):
        ids = folder / how
        run = subprocess.Popen([sys.executable, '-c', CANCELLED, str(Path(__file__).parent), str(ids), how], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        deadline = time.monotonic() + 30
        while not ids.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        started = {int(pid): processes.start_time(int(pid)) for pid in ids.read_text().split()}
        if how == 'ended':
            run.terminate()   # on Windows at once, with no chance to clean up
        run.wait(30)
        left = [pid for pid in started if not processes.wait_gone(pid, 2)]
        check(len(started) == 2 and not left, f'A run that was {how} leaves {len(left)} of {len(started)} processes of its build.')
        for pid in left:
            processes.stop(pid, started[pid])
    # What a run that came to its end leaves is not stopped: compiler servers are shared with other builds. The server gets none of the
    # pipes: run() reads them to their end, so it would come back when the server has ended and there is nothing left to look at.
    script = ("import subprocess, sys; sys.path.insert(0, sys.argv[1]); from liberatools import processes\n"
              "with processes.children_end_with_me(): print(subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).pid)")
    server = int(subprocess.run([sys.executable, '-c', script, str(Path(__file__).parent)], capture_output=True, text=True).stdout)
    check(processes.is_running(server), 'A server that a finished build left was stopped.')
    processes.stop(server, processes.start_time(server))


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix='lfxship-'))
    os.environ |= {'LIBERAFX_LOCK_DIR': str(work / 'locks'), 'LIBERAFX_MEMORY_WAIT_SECONDS': '0'}   # nothing is really built
    for name in [name for name in os.environ if re.match('LIBERAFX_ENGINE_LOCK_OWNER', name)]:
        del os.environ[name]   # under Select-Tests this process may be the child of a holder
    try:
        only_changed_files_are_written(work / 'sync')
        commands_and_failures(work)
        cancelled(work / 'cancelled')
    finally:
        files.remove_tree(work, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    print(f'{len(failures)} problem(s).' if failures else 'OK: the build of the shipped Unreal plugin writes only what changed, builds three targets, reports failures and leaves nothing running when it is cancelled.')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
