"""Big folder trees: copying and deleting them on every system, with read-only files and long paths."""
import concurrent.futures
import os
import shutil
import stat
from pathlib import Path

from .processes import WINDOWS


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


def remove_tree(root: Path, ignore_errors: bool = False) -> None:
    """Deletes a folder with everything in it, read-only files too. One that is not there is fine."""
    def make_writable(function, path, error):
        if isinstance(error, FileNotFoundError):
            return
        try:
            os.chmod(path, stat.S_IRWXU)
            function(path)
        except OSError:
            if not ignore_errors:
                raise
    if root.exists():
        shutil.rmtree(long_path(root), onexc=make_writable)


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
