"""Processes, for every system: is one running, since when, its children, stopping it.

What differs per system is in the functions _windows_*, _linux_* and _mac_*."""
import ctypes
import datetime
import os
import signal
import subprocess
import sys
import time
from pathlib import Path

WINDOWS = sys.platform == 'win32'
MAC = sys.platform == 'darwin'


def start_time(pid: int) -> float | None:
    """When the process started (seconds since 1970, UTC), None when it does not run, 0.0 when it runs but hides its start."""
    if pid <= 0:
        return None
    return _windows_start(pid) if WINDOWS else _mac_start(pid) if MAC else _linux_start(pid)


def is_running(pid: int) -> bool:
    return start_time(pid) is not None


def started_at(pid: int) -> datetime.datetime | None:
    seconds = start_time(pid)
    return datetime.datetime.fromtimestamp(seconds, datetime.timezone.utc) if seconds else None


def parents() -> dict[int, int]:
    """Every process id with that of its parent."""
    return {pid: parent for pid, (parent, _) in (_windows_list() if WINDOWS else _mac_list() if MAC else _linux_list()).items()}


def names() -> dict[int, str]:
    """Every process id with the name of its program."""
    return {pid: name for pid, (_, name) in (_windows_list() if WINDOWS else _mac_list() if MAC else _linux_list()).items()}


def cpu_seconds(pid: int) -> float:
    """The processor time the process has used so far, 0 when it is gone."""
    return _windows_cpu(pid) if WINDOWS else _mac_cpu(pid) if MAC else _linux_cpu(pid)


def tree(root: int) -> list[int]:
    """The process and everything started under it, parents first."""
    children: dict[int, list[int]] = {}
    for pid, parent in parents().items():
        children.setdefault(parent, []).append(pid)
    found = [root]
    for pid in found:
        born = start_time(pid) or 0.0
        for child in children.get(pid, []):
            # A parent's id may be a reused one: a real child is not older than its parent.
            if child not in found and (start_time(child) or born) >= born - 2:
                found.append(child)
    return found


def stop(pid: int) -> None:
    """Ends one process at once; one that is gone already is fine."""
    try:
        os.kill(pid, signal.SIGTERM if WINDOWS else signal.SIGKILL)   # on Windows os.kill is TerminateProcess
    except OSError:
        pass


def stop_tree(root: int) -> None:
    """Ends a process and everything under it, leaves first, so that no child is orphaned before it is stopped."""
    for pid in reversed(tree(root)):
        stop(pid)


def program_name(name: str) -> str:
    """The file name of a program we build, on this system."""
    return f'{name}.exe' if WINDOWS else name


def wait_gone(pid: int, seconds: float) -> bool:
    deadline = time.monotonic() + seconds
    while is_running(pid):
        if time.monotonic() > deadline:
            return False
        time.sleep(0.1)
    return True


def hidden_window() -> dict:
    """Arguments for subprocess that keep a program's window off the screen."""
    if not WINDOWS:
        return {}
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW   # wShowWindow 0 = SW_HIDE
    return {'startupinfo': info, 'creationflags': subprocess.CREATE_NO_WINDOW}


# --- Windows ---------------------------------------------------------------------------------------------------
def _kernel32():
    from ctypes import wintypes
    api = ctypes.WinDLL('kernel32', use_last_error=True)
    api.OpenProcess.restype = wintypes.HANDLE
    api.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    api.GetProcessId.argtypes = api.CloseHandle.argtypes = [wintypes.HANDLE]
    api.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    api.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
    api.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    api.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    api.Process32FirstW.argtypes = api.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.c_void_p]
    return api


def _windows_start(pid: int) -> float | None:
    from ctypes import wintypes
    api = _kernel32()
    query_limited_information, synchronize, access_denied = 0x1000, 0x100000, 5
    handle = api.OpenProcess(query_limited_information | synchronize, False, pid)
    if not handle:
        return 0.0 if ctypes.get_last_error() == access_denied else None
    try:
        # An ended process can still be opened while somebody holds a handle of it: its handle is signalled then (0).
        # OpenProcess also rounds ids down to a multiple of four.
        if api.WaitForSingleObject(handle, 0) == 0 or api.GetProcessId(handle) != pid:
            return None
        created, *others = (wintypes.FILETIME() for _ in range(4))
        if not api.GetProcessTimes(handle, created, *others):
            return 0.0
        ticks = (created.dwHighDateTime << 32) + created.dwLowDateTime   # 100 ns since 1601
        return ticks / 1e7 - 11644473600
    finally:
        api.CloseHandle(handle)


def _windows_cpu(pid: int) -> float:
    from ctypes import wintypes
    api = _kernel32()
    handle = api.OpenProcess(0x1000, False, pid)   # query limited information
    if not handle:
        return 0.0
    try:
        created, ended, kernel, user = (wintypes.FILETIME() for _ in range(4))
        if not api.GetProcessTimes(handle, created, ended, kernel, user):
            return 0.0
        return sum((part.dwHighDateTime << 32) + part.dwLowDateTime for part in (kernel, user)) / 1e7
    finally:
        api.CloseHandle(handle)


def _windows_list() -> dict[int, tuple[int, str]]:
    from ctypes import wintypes

    class ProcessEntry(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('usage', wintypes.DWORD), ('pid', wintypes.DWORD), ('heap', ctypes.c_size_t),
                    ('module', wintypes.DWORD), ('threads', wintypes.DWORD), ('parent', wintypes.DWORD),
                    ('priority', wintypes.LONG), ('flags', wintypes.DWORD), ('name', wintypes.WCHAR * 260)]
    api = _kernel32()
    snapshot = api.CreateToolhelp32Snapshot(0x2, 0)   # TH32CS_SNAPPROCESS
    if snapshot == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        entry = ProcessEntry(size=ctypes.sizeof(ProcessEntry))
        found = {}
        more = api.Process32FirstW(snapshot, ctypes.byref(entry))
        while more:
            found[entry.pid] = entry.parent, entry.name
            more = api.Process32NextW(snapshot, ctypes.byref(entry))
        return found
    finally:
        api.CloseHandle(snapshot)


# --- Linux -----------------------------------------------------------------------------------------------------
def _linux_stat(text: str) -> list[str]:
    """The fields of /proc/<pid>/stat after the program name (which may hold spaces and brackets): state, parent, ..."""
    return text.rpartition(')')[2].split()


def _linux_start(pid: int) -> float | None:
    try:
        fields = _linux_stat(Path(f'/proc/{pid}/stat').read_text(errors='replace'))
        if fields[0] in 'ZX':   # ended, only not collected by its parent yet
            return None
        boot = next(int(line.split()[1]) for line in Path('/proc/stat').read_text().splitlines() if line.startswith('btime '))
        return boot + int(fields[19]) / os.sysconf('SC_CLK_TCK')
    except (OSError, IndexError):
        return None


def _linux_cpu(pid: int) -> float:
    try:
        fields = _linux_stat(Path(f'/proc/{pid}/stat').read_text(errors='replace'))
        return (int(fields[11]) + int(fields[12])) / os.sysconf('SC_CLK_TCK')
    except (OSError, IndexError):
        return 0.0


def _linux_list() -> dict[int, tuple[int, str]]:
    found = {}
    for folder in Path('/proc').iterdir():
        if folder.name.isdigit():
            try:
                text = (folder / 'stat').read_text(errors='replace')
                found[int(folder.name)] = int(_linux_stat(text)[1]), text[text.index('(') + 1:text.rindex(')')]
            except (OSError, IndexError, ValueError):
                pass   # ended meanwhile
    return found


# --- macOS -----------------------------------------------------------------------------------------------------
def _mac_ps(*arguments: str) -> str:
    return subprocess.run(['/bin/ps', *arguments], capture_output=True, text=True, env={**os.environ, 'LC_ALL': 'C'}).stdout


def _mac_start(pid: int) -> float | None:
    fields = _mac_ps('-o', 'state=,lstart=', '-p', str(pid)).split()
    if len(fields) < 6 or fields[0].startswith('Z'):
        return None
    return time.mktime(time.strptime(' '.join(fields[1:6]), '%a %b %d %H:%M:%S %Y'))


def _mac_cpu(pid: int) -> float:
    text = _mac_ps('-o', 'time=', '-p', str(pid)).strip()   # [hours:]minutes:seconds
    return sum(float(part) * 60 ** place for place, part in enumerate(reversed(text.split(':')))) if text else 0.0


def _mac_list() -> dict[int, tuple[int, str]]:
    rows = (line.split(maxsplit=2) for line in _mac_ps('-axo', 'pid=,ppid=,comm=').splitlines())
    return {int(row[0]): (int(row[1]), Path(row[2]).name) for row in rows if len(row) == 3}
