"""Big folder trees: copying and deleting them on every system, with read-only files and long paths."""
import concurrent.futures
import fnmatch
import os
import shutil
import stat
import time
from pathlib import Path

from . import holders
from .processes import WINDOWS


def full_path(text: str) -> Path:
    """An argument as an absolute path with this system's separators, without .. (the engines' own paths are compared with it)."""
    return Path(os.path.abspath(text))


def long_path(path: Path) -> str:
    """Windows refuses paths over 260 characters (Unity's Library has them) unless they are written this way."""
    full = os.path.abspath(path)
    return full if not WINDOWS or full.startswith('\\\\') else '\\\\?\\' + full


def set_read_only(root: Path) -> None:
    """Every file under root; folders stay writable."""
    for folder, _, names in os.walk(long_path(root)):
        for name in names:
            file = os.path.join(folder, name)
            os.chmod(file, stat.S_IMODE(os.stat(file).st_mode) & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH))


# Windows deletes nothing that a process has open or works in. A program that was stopped a moment ago, a build server or a virus
# scanner lets go after some seconds.
_IN_USE = (5, 32, 33, 145)   # access denied, sharing violation, lock violation, folder not empty
_WAITS = (0.5, 1, 2, 4, 8, 15)


def remove_tree(root: Path, ignore_errors: bool = False, waits: tuple[float, ...] = _WAITS) -> None:
    """Deletes a folder with everything in it, read-only files too. One that is not there is fine. What is in use is tried again after each
    of the waits; then the error names who uses it, if Windows tells. ignore_errors: one try, and what cannot go stays."""
    def make_writable(function, path, error):
        if isinstance(error, FileNotFoundError):
            return
        try:
            os.chmod(path, stat.S_IRWXU)
            function(path)
        except OSError:
            if not ignore_errors:
                raise
    for wait in (*(() if ignore_errors else waits), None):
        if not root.exists():
            return
        try:
            return shutil.rmtree(long_path(root), onexc=make_writable)
        except OSError as error:
            if getattr(error, 'winerror', None) not in _IN_USE:
                raise
            if wait is None:
                users = '; '.join(holders.holders(error.filename)) or 'Windows does not tell by whom'
                raise PermissionError(f'{error.filename} cannot be deleted after {len(waits) + 1} tries in {sum(waits):g} s, it is in use: {users}') from error
        time.sleep(wait)


def copy_tree(source: Path, target: Path, skip: tuple[str, ...] = (), workers: int = 16) -> None:
    """Copies a tree over the target with the files' times; the copies are writable, whatever the originals are. skip: files
    or folders that stay out, relative to source, with forward slashes. Several files at once: a Unity Library has tens
    of thousands."""
    left_out = {os.path.normcase(os.path.normpath(item)) for item in skip}
    start, end = long_path(source), long_path(target)

    def copy(pair: tuple[str, str]) -> None:
        shutil.copyfile(*pair)
        times = os.stat(pair[0])
        os.utime(pair[1], ns=(times.st_atime_ns, times.st_mtime_ns))

    files = []
    for folder, folders, names in os.walk(start):
        inside = os.path.relpath(folder, start)
        kept = [name for name in names if os.path.normcase(os.path.normpath(os.path.join(inside, name))) not in left_out]
        folders[:] = [name for name in folders if os.path.normcase(os.path.normpath(os.path.join(inside, name))) not in left_out]
        there = os.path.normpath(os.path.join(end, inside))
        os.makedirs(there, exist_ok=True)
        files += [(os.path.join(folder, name), os.path.join(there, name)) for name in kept]
    with concurrent.futures.ThreadPoolExecutor(workers) as pool:
        for _ in pool.map(copy, files, chunksize=64):
            pass   # raises what a copy raised


def sync_tree(source: Path, target: Path, skip_folders: tuple[str, ...] = (), skip_files: tuple[str, ...] = (), purge: bool = False) -> None:
    """Brings the target up to date with the source: copies only what differs in size or time, so that a build or an import of
    the target stays incremental. purge also deletes what the source does not have. Folders and files whose name (or pattern)
    is in skip_* are left alone on both sides."""
    start, end = long_path(source), long_path(target)

    def skipped(name: str, patterns: tuple[str, ...]) -> bool:
        return any(fnmatch.fnmatch(name, pattern) for pattern in patterns)

    def sync(here: str, there: str) -> None:
        os.makedirs(there, exist_ok=True)
        wanted = {os.path.normcase(item.name): item for item in os.scandir(here)
                  if not skipped(item.name, skip_folders if item.is_dir() else skip_files)}
        present = {os.path.normcase(item.name): item for item in os.scandir(there)}
        for key, old in present.items():
            new = wanted.get(key)
            if new and new.is_dir() == old.is_dir() or not new and not purge or skipped(old.name, skip_folders if old.is_dir() else skip_files):
                continue
            remove_tree(Path(old.path)) if old.is_dir() else remove_file(old.path)
            removed.add(old.path)
        for key, new in wanted.items():
            copy = os.path.join(there, new.name)
            if new.is_dir():
                sync(new.path, copy)
                continue
            old, now = present.get(key), new.stat()
            if old and old.path not in removed:
                before = old.stat()
                if before.st_size == now.st_size and abs(before.st_mtime_ns - now.st_mtime_ns) < 1000:
                    continue
                os.chmod(old.path, stat.S_IRUSR | stat.S_IWUSR)
            shutil.copyfile(new.path, copy)
            os.utime(copy, ns=(now.st_atime_ns, now.st_mtime_ns))
    removed: set[str] = set()
    sync(start, end)


def read_text(path: Path, seconds: float = 10) -> str:
    """The text of a file that somebody has just written or renamed. Windows refuses to open it while a virus scanner looks at it."""
    deadline = time.monotonic() + seconds
    while True:
        try:
            return path.read_text(encoding='utf-8')
        except PermissionError:
            if time.monotonic() > deadline:
                raise
            time.sleep(0.05)


def remove_file(path: Path | str) -> None:
    """Deletes a file, a read-only one too."""
    os.chmod(path, stat.S_IRUSR | stat.S_IWUSR)
    os.remove(path)
