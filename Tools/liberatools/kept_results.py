"""Keeps green results, and takes one over while the whole checkout and everything beside it is as it was (docs/design/local-ci.md, "Green results are kept").

A result must never be taken over by mistake, so whatever cannot be found out raises fixture_cache.Unknown and the suite runs."""
import dataclasses
import functools
import hashlib
import json
import os
import platform
import re
import subprocess
import time
import uuid
from collections.abc import Callable, Iterable
from pathlib import Path

from . import files, fixture_cache, paths, processes
from .fixture_cache import Unknown

VARIABLE = 'LIBERAFX_KEPT_RESULTS'      # off: neither take nor keep; fresh: only keep
FOLDER = 'LIBERAFX_KEPT_RESULTS_FOLDER'
DAYS = 7                                # so every suite runs at least once a week
KEPT = 12                               # of each suite: several branches are worked on at once

# How the runner goes, which no suite reads.
_OF_THE_RUNNER = re.compile(r'LIBERAFX_(KEPT_RESULTS|LOCK_|MEMORY_WAIT|DOTNET_JOBS|FIXTURE_CACHE|FIXTURE_JOBS|MEASURE_|CI_|TEST_TIMINGS|REQUIRE_NO_SKIPS|LOCAL_TEST_PATHS).*')


@dataclasses.dataclass
class Kept:
    """What a later run says about a result that it takes over."""
    commit: str
    made: float
    seconds: float

    def text(self) -> str:
        return f"kept: green on commit {self.commit[:10] or '?'}, {time.strftime('%Y-%m-%d %H:%M', time.localtime(self.made))}, {self.seconds:.0f}s; nothing has changed"


def mode() -> str:
    value = os.environ.get(VARIABLE, '')
    if value not in ('', 'off', 'fresh'):
        raise ValueError(f'{VARIABLE} is {value!r}; it is off, fresh or not set')
    return value


def _digest(value) -> str:
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


# --- Files --------------------------------------------------------------------------------------------------------------
def folder_hash(folder: Path, without: Iterable[str] = ()) -> str:
    """All files below it, also behind a link. without: names of folders, in small letters, that are left out wherever they are."""
    found = {}
    for root, names, here in os.walk(folder, followlinks=True):
        names[:] = [name for name in names if name.lower() not in without]
        found |= {Path(root, name).relative_to(folder).as_posix(): fixture_cache._hash(Path(root, name)) for name in here}
    return _digest(found)


class Places:
    """Folders that lie elsewhere in another worktree: a path below one is written as {name}/..."""

    def __init__(self, **folders: Path | str):
        self._folders = sorted(((name, str(files.full_path(str(folder))).replace('\\', '/').rstrip('/')) for name, folder in folders.items()),
                               key=lambda item: -len(item[1]))

    def text(self, text: str) -> str:
        """A command or a variable with every such folder in it written short."""
        for name, folder in self._folders:
            text = re.sub(re.escape(folder).replace('/', r'[\\/]') + r'(?![\w.-])', lambda _, name=name: f'{{{name}}}', text, flags=re.IGNORECASE if processes.WINDOWS else 0)
        return text


# --- What every suite depends on -------------------------------------------------------------------------------------------
@functools.cache
def system() -> dict[str, str]:
    """What a suite reads of the machine: the system, the graphics drivers, the fonts."""
    found = {'system': platform.platform(), 'processor': platform.processor()}
    if processes.WINDOWS:
        import winreg
        adapters = r'SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'
        drivers = []
        try:
            found['system'] += ' ' + str(winreg.QueryValueEx(winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SOFTWARE\Microsoft\Windows NT\CurrentVersion'), 'UBR')[0])
            with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, adapters) as key:
                for index in range(winreg.QueryInfoKey(key)[0]):
                    if (name := winreg.EnumKey(key, index)).isdigit():
                        with winreg.OpenKey(key, name) as adapter:
                            drivers.append(' '.join(str(winreg.QueryValueEx(adapter, value)[0]) for value in ('DriverDesc', 'DriverVersion')))
            fonts = [Path(os.environ['SystemRoot'], 'Fonts'), Path(os.environ.get('LOCALAPPDATA', '-'), 'Microsoft/Windows/Fonts')]
            found['fonts'] = _digest([(entry.name, entry.stat().st_size) for folder in fonts if folder.is_dir() for entry in sorted(os.scandir(folder), key=lambda entry: entry.name)])
        except OSError as error:
            raise Unknown(f'the graphics driver: {error}') from error
        found['graphics'] = ', '.join(sorted(drivers))
    return found


def commit_of(repository: Path) -> str:
    done = subprocess.run(['git', '-C', str(repository), 'rev-parse', 'HEAD'], stdin=subprocess.DEVNULL, capture_output=True, text=True, **processes.hidden_window())
    return done.stdout.strip()


# --- The store ------------------------------------------------------------------------------------------------------------
class Store:
    """One file for each result, in a folder for each suite. Several runs write at the same time."""

    def __init__(self, folder: Path | None = None):
        given = os.environ.get(FOLDER)
        self.folder = folder or (Path(given) if given else paths.workspace_or_temp('.kept-results', 'liberafx-kept-results'))

    def _entries(self, suite: str) -> list[Path]:
        """The newest first. A file that another run deletes meanwhile is left out."""
        found = []
        for path in (self.folder / _file_name(suite)).glob('*.json'):
            try:
                found.append((path.stat().st_mtime, path))
            except FileNotFoundError:
                pass
        return [path for _, path in sorted(found, reverse=True)]

    def find(self, suite: str, parts: dict[str, str], now: Callable[[str], str] | None = None) -> Kept | None:
        """The result of a run with these parts, all of whose files are now as they were then. now: short path -> its state."""
        for path in self._entries(suite):
            try:
                entry = json.loads(path.read_text(encoding='utf-8'))
                kept = Kept(**entry['result'])
                if entry['parts'] == parts and 0 <= time.time() - kept.made < DAYS * 86400 and all(now and now(name) == state for name, state in entry['files'].items()):
                    os.utime(path)   # what is used stays longer; its age is in the result
                    return kept
            except (OSError, ValueError, KeyError, TypeError):   # half written, deleted, or of an older program
                continue
        return None

    def why_not(self, suite: str, parts: dict[str, str], now: Callable[[str], str] | None = None) -> str:
        """What is different from the newest result."""
        for path in self._entries(suite):
            try:
                entry = json.loads(path.read_text(encoding='utf-8'))
                different = sorted(name for name in entry['parts'].keys() | parts.keys() if entry['parts'].get(name) != parts.get(name))
                different += [name for name, state in entry['files'].items() if not now or now(name) != state] if not different else []
            except (OSError, ValueError, KeyError):
                continue
            return f"changed: {', '.join(different[:3])}{f' and {len(different) - 3} more' if len(different) > 3 else ''}" if different else f'older than {DAYS} days'
        return 'no green result is kept'

    def keep(self, suite: str, parts: dict[str, str], read: dict[str, str], result: Kept) -> None:
        folder = self.folder / _file_name(suite)
        folder.mkdir(parents=True, exist_ok=True)
        new = folder / f'{uuid.uuid4().hex}.new'
        new.write_text(json.dumps({'parts': parts, 'files': read, 'result': dataclasses.asdict(result)}), encoding='utf-8')
        new.replace(new.with_suffix('.json'))
        for old in self._entries(suite)[KEPT:]:
            old.unlink(missing_ok=True)

    def forget(self, suite: str) -> None:
        """After a red result: whatever was green may have been luck."""
        for path in self._entries(suite):
            path.unlink(missing_ok=True)


def _file_name(suite: str) -> str:
    return re.sub(r'[^\w.-]', '_', suite.strip('-'))


# --- The whole checkout -----------------------------------------------------------------------------------------------------
# What engines and builds write into a project: made again from the rest of it.
STATE = {'.git', '.vs', 'binaries', 'intermediate', 'saved', 'deriveddatacache', 'library', 'temp', 'logs', 'obj', 'usersettings', 'build', '.godot'}


def whole_checkout(repository: Path, commands: list[str], places: Places, read: dict[str, Path | str], tools: dict[str, str] | None = None) -> dict[str, str]:
    """The key of a suite. commands: everything the run would execute. read: name -> a file or folder outside of the checkout
    that it reads, by content without the folders of STATE."""
    found, _ = fixture_cache.every_file(repository)
    if not commands:
        raise Unknown('no command')
    parts = {'checkout': _digest(found), **system(), **(tools or fixture_cache.toolchain()), 'commands': places.text('\n'.join(commands))}
    parts |= {name: places.text(value) for name, value in fixture_cache.variables().items() if not _OF_THE_RUNNER.fullmatch(name.removeprefix('variable:').upper())}
    parts |= {places.text(name): state for name, state in fixture_cache.files_above(repository).items()}
    return parts | contents(read)


def contents(read: dict[str, Path | str]) -> dict[str, str]:
    parts = {}
    for name, path in read.items():
        if not Path(path).exists():
            raise Unknown(f'{path} is not there')
        parts[name] = folder_hash(Path(path), STATE) if Path(path).is_dir() else fixture_cache._hash(Path(path))
    return parts
