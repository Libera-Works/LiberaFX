"""Checks Tools/liberatools/unreal_ship_build.py without an engine: what is written again between two builds, which commands run,
what a failure says, and what is left behind."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from liberatools import engine_run, files, unreal_ship_build
from liberatools.unreal_ship_build import PLUGIN, BuildFailed, Engine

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
        if command[0] == 'pwsh':
            place = Path(command[command.index('-OutputDirectory') + 1]) / 'UE5.9' / PLUGIN
            script = f'import pathlib; p = pathlib.Path({str(place)!r}); p.mkdir(parents=True); (p / "a.cpp").write_text("a")\n' + programs['stage']
        return subprocess.Popen([sys.executable, '-c', script], **options)

    def build(how=unreal_ship_build.build_warm, place: Path = folder / 'w') -> str:
        """What the failure says, '' when it passes."""
        commands.clear()
        try:
            how(engine, place, folder / 'logs')
            return ''
        except BuildFailed as error:
            return str(error)
    kept, engine_run.start = engine_run.start, start
    try:
        write(folder / 'UE', {'Engine/Build/Build.version': '{"MajorVersion": 5, "MinorVersion": 9}'})
        engine, output = Engine.at(folder / 'UE'), folder / 'w'
        check(build() == '', 'A build that passes fails.')
        text = ' '.join(commands[-1])
        for target in ('UnrealEditor {} Development', 'UnrealGame {} Development', 'UnrealGame {} Shipping'):
            check(f'-Target={target.format(unreal_ship_build.platform())} -Project=' in text, f'{target} is not built: {text}')
        check('-DryRun' in commands[0] and '-EngineVersion 5.9' in ' '.join(commands[0]), f'The staging is called as {commands[0]}.')
        check(not (output / 's').exists() and (output / f'p/Plugins/{PLUGIN}/a.cpp').exists(), 'The staging stays, or the project does not.')
        programs['build'] = 'print("x.cpp(3): error C2065: it is not declared"); raise SystemExit(6)'
        said = build()
        check('error C2065' in said and 'exit 6' in said and str(folder / 'logs/build.log') in said, f'A failed build says: {said}')
        programs['build'] = 'print("[267 characters] G:/deep/x.obj"); raise SystemExit(6)' + chr(10) * 30
        check('[267 characters] G:/deep/x.obj' in build(), 'A path the build tool finds too long is not shown.')
        programs['stage'] = 'print("Sources are missing"); raise SystemExit(1)'
        said = build()
        check('Sources are missing' in said and len(commands) == 1 and not (output / 's').exists(), f'A failed staging says: {said}')
        programs['stage'] = ''
        check(build(unreal_ship_build.build_clean) == '' and not (output / 'c5.9').exists(), 'The clean build fails or leaves its folder.')
        check('-DryRun' not in commands[0] and '-UnrealEngineRoot' in commands[0], f'The clean build is called as {commands[0]}.')
        if sys.platform == 'win32':
            said = build(place=folder / ('long' * 20))
            check('too long' in said and not commands, f'A path that is too long says: {said}')
        try:
            Engine.at(folder)
            failures.append('A folder without an engine is accepted.')
        except BuildFailed:
            pass
    finally:
        engine_run.start = kept


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix='lfxship-'))
    os.environ['LIBERAFX_LOCK_DIR'] = str(work / 'locks')
    for name in [name for name in os.environ if re.match('LIBERAFX_ENGINE_LOCK_OWNER', name)]:
        del os.environ[name]   # under Select-Tests this process may be the child of a holder
    try:
        only_changed_files_are_written(work / 'sync')
        commands_and_failures(work)
    finally:
        files.remove_tree(work, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    print(f'{len(failures)} problem(s).' if failures else 'OK: the build of the shipped Unreal plugin writes only what changed, builds three targets and reports failures.')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
