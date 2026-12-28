"""Builds the Unreal plugin as it is shipped: the copied plugin, for the editor, the game and the shipping game.

The test suites build the plugin through a link and for the editor only. What only the copy compiles, and what only a game target
refuses, showed first when a release was packaged. Two ways:

- warm (everyday): the plugin is staged by the release's own script (Build-UnrealBinaryPlugin.py --dry-run: export, then installer)
  and brought into a project that stays between runs, writing only files whose content changed. Then one call of the build tool
  builds the three targets that BuildPlugin builds, incrementally.
- clean (before a release): the release's own script builds from nothing, in a scratch folder.
- single files (before a merge to main): as warm, in a project of its own, with SINGLE_FILES.

Both need a short place: the work folder of Select-Tests is too deep for them. So the caller gives one, and the logs go elsewhere."""
import filecmp
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from . import engine_lock, engine_run, files, paths, processes, unreal_build
from .packaging import PLUGIN, Engine, PackagingFailed, unreal_platform
from .suite_run import folder_key

# What BuildPluginCommand.Automation.cs of the engine builds for -TargetPlatforms=<this system>.
TARGETS = (('UnrealEditor', 'Development'), ('UnrealGame', 'Development'), ('UnrealGame', 'Shipping'))
# What a build makes in the plugin; it stays between runs.
OUTPUT = ('Binaries', 'Intermediate')
# The longest path a build of the plugin makes below the project's folder, rounded up (165 in 5.9: the dependency
# file of a module's compiled source in Plugins/<plugin>/Intermediate/Build/...). Over 259 characters in all, the compiler cannot write it.
LONGEST_BELOW = 200
# Each file alone. The build tool joins many files into one and gives them a header compiled in advance, so a file that forgot an include
# compiles until another file moves: batch 16 was red for a header that nobody had touched.
SINGLE_FILES = ('-DisableUnity', '-NoPCH', '-IncludeHeaders')
# The build tool starts one compiler for each core and looks only at the free RAM. 16 of them took 28 GB of commit within a second on
# 2026-12-23, and the CI's Unreal editor beside them was stopped. 8 leave room for it. A fixed number: the build tool plans everything
# anew when its arguments change.
COMPILERS = min(8, max(1, (os.cpu_count() or 2) // 2))
_TELLING = re.compile(r'\b(fatal )?error\b|Result: Failed|\bBUILD FAILED\b|\[\d+ characters\]', re.IGNORECASE)


def default_place(single_files: bool = False) -> Path:
    """Short, one for each checkout, and the same in every run: the warm project (4 GB) stays there."""
    name = f"{'uf' if single_files else 'us'}-{folder_key(paths.REPOSITORY, 6)}"
    return paths.workspace_or_temp(name, f'lfx{name}')


def bring_up_to_date(staged: Path, plugin: Path) -> int:
    """Makes the plugin the staged one and returns how many files changed. A file with the same content keeps its time, so the
    build tool compiles only what changed; a file that is not staged any more goes, or the next build would still compile it."""
    def listed(root: Path) -> dict[str, Path]:
        found = {}
        for folder, folders, names in os.walk(root):
            if Path(folder) == root:
                folders[:] = [name for name in folders if name not in OUTPUT]
            found |= {(Path(folder) / name).relative_to(root).as_posix(): Path(folder) / name for name in names}
        return found
    wanted, there = listed(staged), listed(plugin)
    old = [name for name in there if name not in wanted]
    new = [name for name, file in wanted.items() if name not in there or not filecmp.cmp(file, there[name], shallow=False)]
    for name in old:
        files.remove_file(there[name])
    for name in new:
        target = plugin / name
        target.parent.mkdir(parents=True, exist_ok=True)
        if name in there:
            files.remove_file(target)
        shutil.copyfile(wanted[name], target)   # with the time of now: later than what was built from the old one
    return len(old) + len(new)


def _run(command: list[str], log: Path, what: str) -> None:
    def build() -> tuple[engine_run.Exit, str]:
        with open(log, 'wb') as output:
            process = engine_run.start(command, stdout=output, stderr=subprocess.STDOUT)
            try:
                ended = engine_run.wait(process, 0)
            except BaseException:   # interrupted: the build ends before the caller frees the lock
                processes.stop_tree(process.pid)
                raise
        return ended, log.read_text(encoding='utf-8', errors='replace')
    ended, text = unreal_build.twice(build)
    if ended.passed:
        return
    lines = text.splitlines()
    telling = list(dict.fromkeys(line.strip() for line in lines if _TELLING.search(line)))
    raise PackagingFailed('\n'.join([f'{what}: {ended.text()}. Log: {log}', *(telling[:20] or lines[-20:])]))


def _make(*folders: Path) -> None:
    for folder in folders:
        folder.mkdir(parents=True, exist_ok=True)


def _script(*arguments: str) -> list[str]:
    return [sys.executable, '-B', str(paths.REPOSITORY / 'Tools/Build-UnrealBinaryPlugin.py'), '--allow-dirty', *arguments]


def stage(engine: Engine, staging: Path, log: Path) -> None:
    """<staging>/UE<version>/LiberaRuntimeForUnreal: the plugin of this checkout as it is shipped, not built."""
    _run(_script('--dry-run', '--engine-version', engine.version, '--output-directory', str(staging)), log, 'Staging the plugin failed')


def check_shipping(plugin: Path) -> None:
    """The shipping game has no code of the live preview (#574), and the development game has it, so this check sees it."""
    found = {}
    for configuration in ('Development', 'Shipping'):
        # The list of the build tool: objects of an older build stay in the folder, and a module that is gone keeps its list.
        lists = [file for file in (plugin / 'Intermediate/Build').glob(f'**/UnrealGame/{configuration}/*/*.precompiled') if (plugin / 'Source' / file.stem).is_dir()]
        if not lists:
            raise PackagingFailed(f'The build tool did not write which objects belong to the {configuration} game.')
        objects = {file.parent / name for file in lists for name in json.loads(file.read_text('utf-8-sig'))['OutputFiles']}
        found[configuration] = sorted(file.name for file in objects if b'libera_live_preview_' in file.read_bytes())
    if found['Shipping']:
        raise PackagingFailed(f"The shipping game contains the live preview: {', '.join(found['Shipping'])}")
    if not found['Development']:
        raise PackagingFailed('The development game has no live preview, or this check does not find it.')


def build_warm(engine: Engine, place: Path, output: Path, options: tuple[str, ...] = ()) -> None:
    """In place: p (the project) and s (the staging, deleted at the end). In output: the logs."""
    project, staging = place / 'p', place / 's'
    if processes.WINDOWS and len(str(project)) + LONGEST_BELOW > 259:
        raise PackagingFailed(f'{project} is too long a place: the build would pass 259 characters. Give a shorter --place.')
    files.remove_tree(staging)
    _make(place, output)
    try:
        stage(engine, staging, output / 'stage.log')
        host, plugin = project / 'LiberaShip.uproject', project / 'Plugins' / PLUGIN
        with engine_lock.EngineLocks().compiling(f'shipped Unreal {engine.version} plugin, incremental build', unreal=True):
            plugin.mkdir(parents=True, exist_ok=True)
            if not host.is_file():
                engine_run.write_json(host, {'FileVersion': 3, 'Plugins': [{'Name': PLUGIN, 'Enabled': True}]})
            changed = bring_up_to_date(staging / f'UE{engine.version}' / PLUGIN, plugin)
            print(f'{changed} file(s) of the plugin changed since the last build in {project}')
            targets = [f'-Target={name} {unreal_platform()} {configuration} -Project="{host}" -plugin="{plugin / (PLUGIN + ".uplugin")}" -nohotreload'
                       for name, configuration in TARGETS]
            started = time.monotonic()
            _run(unreal_build.with_own_log([str(engine.build_tool), *targets, *options, '-WaitMutex', f'-MaxParallelActions={COMPILERS}'], output / 'build-tool/Log.txt'), output / 'build.log', f'The shipped plugin does not build for Unreal {engine.version}')
            check_shipping(plugin)
            print(f'Built in {time.monotonic() - started:.0f}s, without the staging and the wait for the lock')
    finally:
        files.remove_tree(staging, ignore_errors=True)


def build_clean(engine: Engine, place: Path, output: Path) -> None:
    """In place: a scratch folder that is deleted. In output: the log."""
    _make(place, output)
    scratch = place / f'c{engine.version}'
    files.remove_tree(scratch)
    try:
        _run(_script('--unreal-engine-root', str(engine.root), '--output-directory', str(scratch)), output / f'clean-{engine.version}.log',
             f'The release build of the plugin fails for Unreal {engine.version}')
    finally:
        files.remove_tree(scratch, ignore_errors=True)
