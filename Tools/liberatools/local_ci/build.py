"""The CI's worktree, its one warm build per engine, and the check that the binaries belong to the tested commit.

The build tools work incrementally in folders that stay between runs. stamps/<engine>.json keeps a key over the compiled sources
of the commit that was built, and the hashes of the binaries; untrusted() compares them after a run."""
import datetime
import hashlib
import itertools
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from .. import files, holders, processes
from . import git, store
from .store import CannotRun, Ci

_PLUGIN = 'Plugins/Unreal/LiberaRuntimeForUnreal'
_SOURCES = {
    'godot': ['Core/Source', 'Core/include', 'Plugins/Godot'],
    'unreal': ['Core/Source', 'Core/include', f'{_PLUGIN}/Source'],
    'unity': ['Core/Source', 'Core/include', 'Core/CMakeLists.txt']}   # its library; scripts are compiled by Unity itself
# Only files a compiler reads: a changed text file must not look like a change that needs a new binary.
_COMPILED = re.compile(r'\.(c|cc|cpp|h|hpp|inl|cmake|cs)$|CMakeLists\.txt$')


def _key(ci: Ci, engine: str, commit: str) -> str:
    tracked = [line for line in git.run(ci, 'ls-tree', '-r', commit, '--', *_SOURCES[engine]).lines if _COMPILED.search(line)]
    return hashlib.sha256('\n'.join(tracked).encode()).hexdigest().upper()


def _hash(file: Path) -> str:
    with open(file, 'rb') as opened:
        return hashlib.file_digest(opened, 'sha256').hexdigest().upper()


_UNITY_LIBRARIES = ('liberafx_native', 'liberafx_live_preview')   # the game's, and the editor's (#574)


def _binaries(ci: Ci, engine: str) -> list[Path]:
    match engine:
        case 'godot':
            folder, name = Path(ci.config.godotBuildDir), processes.library_name('liberafx_godot')
        case 'unreal':
            platform = 'Win64' if processes.WINDOWS else 'Mac' if processes.MAC else 'Linux'
            folder, name = ci.worktree / _PLUGIN / 'Binaries' / platform, processes.library_name('UnrealEditor-*')
        case _:
            folder = ci.work / ('native/Release' if processes.WINDOWS else 'native')
            return [file for name in _UNITY_LIBRARIES for file in sorted(folder.rglob(processes.library_name(name)))]
    return sorted(folder.rglob(name))


def _foreign(ci: Ci, engine: str, binaries: list[Path]) -> str:
    """Is this a build of some other checkout? Why, or ''."""
    if engine == 'godot':
        cache = Path(ci.config.godotBuildDir, 'CMakeCache.txt')
        source = re.search(r'(?m)^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$', cache.read_text(encoding='utf-8', errors='replace')) if cache.is_file() else None
        if source and not files.full_path(source[1].strip()).is_relative_to(files.full_path(ci.worktree)):
            return f'the build folder belongs to {source[1].strip()}'
    if engine == 'unreal':
        marker = ci.worktree / _PLUGIN / '.libera-core-source-path'
        core = marker.read_text(encoding='utf-8-sig').strip() if marker.is_file() else ''
        if core and files.full_path(core) != files.full_path(ci.worktree / 'Core'):
            return f'the plugin compiles the Core of {core}'
    if engine == 'unity':
        for name in _UNITY_LIBRARIES:
            built = next((file for file in binaries if file.name == processes.library_name(name)), None)
            staged = Path(ci.config.unityProject, 'Assets/Plugins/x86_64', processes.library_name(name))
            if built and (not staged.is_file() or _hash(staged) != _hash(built)):
                return f'{staged.name} in the Unity project is not the one just built'
    return ''


def _stamp(ci: Ci, engine: str, kind: str = '') -> Path:
    return ci.root / 'stamps' / f'{engine}{kind}.json'


def start_attempt(ci: Ci, engine: str, commit: str) -> None:
    """Before a run: since when every build of this engine was of these sources."""
    file, key = _stamp(ci, engine, '.attempt'), _key(ci, engine, commit)
    if (store.read_json(file) or {}).get('key') != key:
        store.write_json(file, {'key': key, 'since': store.now()})


def untrusted(ci: Ci, engine: str, commit: str, run_started: float) -> str:
    """Why the binaries of an engine cannot be trusted for this commit, or '' when they can (and then the stamp is renewed)."""
    binaries = _binaries(ci, engine)
    if not binaries:
        return 'no binary was built'
    if why := _foreign(ci, engine, binaries):
        return why
    key, hashes = _key(ci, engine, commit), {str(binary): _hash(binary) for binary in binaries}
    newest = max(binary.stat().st_mtime for binary in binaries)
    stamp = store.read_json(_stamp(ci, engine))
    if newest < run_started:   # this run built nothing
        attempt = store.read_json(_stamp(ci, engine, '.attempt')) or {}
        if stamp and stamp['key'] == key:
            if any(stamp['binaries'].get(name) != value for name, value in hashes.items()):
                return 'a binary changed outside a run'
        # An earlier run of the same sources may have built them and then ended before its check (stopped, or the engine died).
        elif attempt.get('key') != key or newest < store.seconds(attempt['since']):
            return f"the sources changed since {git.short(stamp['commit'])}, but no binary was written in this run" if stamp else \
                'the binaries are older than this run and nothing says what they were built from'
    store.write_json(_stamp(ci, engine), {'engine': engine, 'commit': commit, 'key': key, 'binaries': hashes, 'checked': store.now()})
    return ''


def remove_folder(ci: Ci, folder: Path) -> None:
    """Deletes a folder of the CI. A link goes as a link: its target may be somebody's worktree."""
    full, root = files.full_path(folder), files.full_path(ci.root)
    own = [root, *map(files.full_path, (ci.worktree, ci.work, ci.config.godotBuildDir, ci.config.unityProject))]
    if full == root or not any(full.is_relative_to(place) for place in own):
        raise ValueError(f'Not a folder of the CI: {full}')
    if full.is_symlink() or full.is_junction():
        os.unlink(full)
    else:
        files.remove_tree(full)


def clear(ci: Ci, engine: str) -> None:
    """The next build starts from nothing."""
    match engine:
        case 'godot':
            folders = [Path(ci.config.godotBuildDir)]
        case 'unreal':
            folders = [ci.worktree / _PLUGIN / name for name in ('Binaries', 'Intermediate')]
        case _:
            folders = [ci.work / 'native']
    for folder in folders:
        remove_folder(ci, folder)
    for kind in ('', '.attempt'):
        _stamp(ci, engine, kind).unlink(missing_ok=True)


def set_worktree(ci: Ci, commit: str, run: Path) -> None:
    """Puts the CI's worktree on a commit: no local changes, but every ignored build output stays. When a file is changed all the same,
    a second try after a moment: git also calls a file changed that it cannot open, because another program has it open just then. What
    there was to see goes into the run's folder."""
    tree = ci.worktree
    if not (tree / '.git').exists():
        git.run(ci, 'worktree', 'prune')
        git.run(ci, 'worktree', 'add', '--quiet', '--detach', str(tree), commit)
    own = Path(git.line(ci, 'rev-parse', '--path-format=absolute', '--git-dir', at=tree))
    if files.full_path(own.parent.parent) != files.full_path(ci.git_dir):
        raise RuntimeError(f'{tree} is not a worktree of {ci.git_dir}.')
    for last in (False, True):
        try:
            _check_out(ci, commit, own)
            dirty = git.run(ci, 'status', '--porcelain', at=tree).lines
            head = git.resolve(ci, 'HEAD', tree)
            problem = ', '.join(dirty[:5]) or ('' if head == commit else f'it is at {head}')
        except RuntimeError as error:   # git could not write or delete a file
            dirty, problem = [], str(error)
        if not problem:
            return
        report = _keep_evidence(ci, commit, problem, dirty, run)
        if last:
            raise RuntimeError(f'The CI worktree is not clean at {commit}, twice: {problem}; see {report}')
        ci.log(f'  The CI worktree was not clean at {git.short(commit)}, once more: {problem}; see {report}')
        time.sleep(_SECOND_TRY_SECONDS)


_SECOND_TRY_SECONDS = 3


def _check_out(ci: Ci, commit: str, own: Path) -> None:
    tree = ci.worktree
    # Only the runner uses this worktree, so a lock left here is from a runner that was killed.
    (own / 'index.lock').unlink(missing_ok=True)
    git.run(ci, 'reset', '--quiet', '--hard', at=tree)
    git.run(ci, 'clean', '-fdq', at=tree)
    git.run(ci, 'checkout', '--quiet', '--detach', commit, at=tree)
    # Again: what the last commit ignored can be an unknown file in this one.
    git.run(ci, 'clean', '-fdq', at=tree)


def _keep_evidence(ci: Ci, commit: str, problem: str, dirty: list[str], run: Path) -> Path:
    """Who has the changed files open, their size and time, and what git says about them a moment later. The next try writes them anew."""
    names = [line[3:].strip('"') for line in dirty[:20]]
    found = []
    for name in names:   # first, before the other program lets go
        try:
            there = (ci.worktree / name).stat()
            size = f'{there.st_size} bytes, written {datetime.datetime.fromtimestamp(there.st_mtime).isoformat()}'
            (ci.worktree / name).read_bytes()
        except OSError as error:
            size = f'cannot be read: {error}'
        found += [f'{name}: {size}', *(f'  open in {user}' for user in holders.holders(ci.worktree / name))]

    def says(*arguments: str) -> list[str]:
        done = git.run(ci, *arguments, at=ci.worktree, check=False)
        return ['', f"$ git {' '.join(arguments)}", *done.lines[:2000], *filter(None, [done.error])]
    run.mkdir(parents=True, exist_ok=True)
    report = next(file for number in itertools.count(1) if not (file := run / f'worktree-not-clean-{number}.txt').exists())
    report.write_text('\n'.join([f'{store.now()} at {commit}: {problem}', '', *dirty, '', *found, *says('status', '--porcelain'),
                                 *(says('ls-files', '--eol', '--', *names) + says('diff', '--', *names) if names else [])]) + '\n', encoding='utf-8')
    return report


# --- Unreal's project ------------------------------------------------------------------------------------------------------
def prepare_unreal(ci: Ci, source: str) -> Path:
    """The CI's own copy of the Unreal test project, without build output and without links into other checkouts."""
    project = files.full_path(source)
    if project.suffix != '.uproject' or not project.is_file():
        raise ValueError(f'Not an Unreal project file: {project}')

    def left_out(folder: str, names: list[str]) -> list[str]:
        return [name for name in names if name in ('Saved', 'Intermediate', 'DerivedDataCache', '.vs')
                or os.path.islink(os.path.join(folder, name)) or os.path.isjunction(os.path.join(folder, name))]
    target = ci.root / 'ue' / project.stem
    shutil.copytree(files.long_path(project.parent), files.long_path(target), ignore=left_out, dirs_exist_ok=True)
    settings = ci.root / 'config.json'
    store.write_json(settings, {**(store.read_json(settings) or {}), 'unrealProject': str(target / project.name)})
    return target / project.name


def connect_unreal(ci: Ci) -> None:
    """The project sees the plugin of the CI's worktree through a link, so a checkout is all it takes to change the sources."""
    if not ci.config.unrealProject:
        raise CannotRun('There is no Unreal project for the CI yet: run LocalCi.py prepare --unreal-source <project>.uproject once.')
    script, project = ci.worktree / 'Plugins/Unreal/Install-LiberaRuntimeForUnreal.py', str(Path(ci.config.unrealProject).parent)
    command = [sys.executable, '-B', str(script), '--project-path', project, '--link']
    if not script.is_file():   # a commit from before #315 stage 7
        command = ['pwsh', '-NoProfile', '-File', str(script.with_suffix('.ps1')), '-ProjectPath', project, '-Link']
    done = subprocess.run(command, capture_output=True, text=True, errors='replace', **processes.hidden_window())
    if done.returncode:
        raise CannotRun(f'Linking the plugin into {ci.config.unrealProject} failed: {(done.stdout + done.stderr).strip()[-500:]}')
