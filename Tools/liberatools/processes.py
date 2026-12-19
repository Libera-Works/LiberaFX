"""Processes, for every system: is one running, since when, its children, stopping it.

What differs per system is in the functions _windows_*, _linux_* and _mac_*."""
import contextlib
import ctypes
import dataclasses
import datetime
import os
import signal
import subprocess
import sys
import time
from collections.abc import Iterator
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


@dataclasses.dataclass
class MachineMemory:
    """In bytes. Commit is what the system can promise to programs: RAM and page file (swap)."""
    ram: int
    free_ram: int
    commit: int
    free_commit: int


def machine_memory() -> MachineMemory:
    return _windows_machine_memory() if WINDOWS else _mac_machine_memory() if MAC else _linux_machine_memory()


def memory(pid: int) -> int:
    """The bytes the process holds for itself (RAM and page file), 0 when it is gone. macOS: the part in RAM."""
    return _windows_memory(pid) if WINDOWS else _mac_memory(pid) if MAC else _linux_memory(pid)


def tree(root: int, keep: tuple[str, ...] = ()) -> list[int]:
    """The process and everything started under it, parents first. keep: programs that are left out, with what they started."""
    called = names() if keep else {}
    children: dict[int, list[int]] = {}
    for pid, parent in parents().items():
        children.setdefault(parent, []).append(pid)
    found = [root]
    for pid in found:
        born = start_time(pid) or 0.0
        for child in children.get(pid, []):
            # A parent's id may be a reused one: a real child is not older than its parent.
            if child not in found and called.get(child) not in keep and (start_time(child) or born) >= born - 2:
                found.append(child)
    return found


def stop(pid: int) -> None:
    """Ends one process at once; one that is gone already is fine."""
    try:
        os.kill(pid, signal.SIGTERM if WINDOWS else signal.SIGKILL)   # on Windows os.kill is TerminateProcess
    except OSError:
        pass


def stop_tree(root: int, keep: tuple[str, ...] = ()) -> None:
    """Ends a process and everything under it, leaves first, so that no child is orphaned before it is stopped."""
    for pid in reversed(tree(root, keep)):
        stop(pid)


@contextlib.contextmanager
def children_end_with_me() -> Iterator[None]:
    """Inside, whatever ends this process also ends everything it started: an engine lock is free as soon as its holder is gone, and a
    build that runs on would disturb the next holder. Windows: also when this process is killed at once (a job object). Elsewhere
    when it is asked to end (SIGTERM); SIGKILL leaves the children. What is still there at the normal end stays, as it may be a
    server that other builds share."""
    if WINDOWS:
        with _windows_job():
            yield
        return
    def ended(*_) -> None:
        raise SystemExit(128 + signal.SIGTERM)   # whoever waits for a child stops it on the way out
    before = signal.signal(signal.SIGTERM, ended)
    try:
        yield
    finally:
        signal.signal(signal.SIGTERM, before)


def program_name(name: str) -> str:
    """The file name of a program we build, on this system."""
    return f'{name}.exe' if WINDOWS else name


def library_name(name: str) -> str:
    """The file name of a shared library we build, on this system."""
    return f'{name}.dll' if WINDOWS else f'lib{name}.dylib' if MAC else f'lib{name}.so'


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


@contextlib.contextmanager
def _windows_job() -> Iterator[None]:
    from ctypes import wintypes

    class Limits(ctypes.Structure):   # JOBOBJECT_EXTENDED_LIMIT_INFORMATION
        _fields_ = [('process_time', wintypes.LARGE_INTEGER), ('job_time', wintypes.LARGE_INTEGER), ('flags', wintypes.DWORD),
                    ('min_set', ctypes.c_size_t), ('max_set', ctypes.c_size_t), ('active', wintypes.DWORD), ('affinity', ctypes.c_size_t),
                    ('priority', wintypes.DWORD), ('scheduling', wintypes.DWORD), ('io', ctypes.c_ulonglong * 6),
                    ('process_memory', ctypes.c_size_t), ('job_memory', ctypes.c_size_t), ('peak_process', ctypes.c_size_t), ('peak_job', ctypes.c_size_t)]
    api = _kernel32()
    api.CreateJobObjectW.restype = api.GetCurrentProcess.restype = wintypes.HANDLE
    api.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
    api.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    api.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
    extended_limits, breakaway_ok, kill_on_close = 9, 0x800, 0x2000   # mspdbsrv.exe, which all builds share, breaks away
    job = api.CreateJobObjectW(None, None)

    def limit(flags: int) -> bool:
        limits = Limits(flags=flags)
        return api.SetInformationJobObject(job, extended_limits, ctypes.byref(limits), ctypes.sizeof(limits))
    if not job or not limit(breakaway_ok | kill_on_close) or not api.AssignProcessToJobObject(job, api.GetCurrentProcess()):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        yield   # the system closes the handle when this process ends, and the job's processes end with it
    finally:
        limit(breakaway_ok)
        api.CloseHandle(job)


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


def _windows_memory(pid: int) -> int:
    from ctypes import wintypes

    class Counters(ctypes.Structure):   # PROCESS_MEMORY_COUNTERS_EX
        _fields_ = [('size', wintypes.DWORD), ('faults', wintypes.DWORD),
                    *((name, ctypes.c_size_t) for name in ('peak_set', 'set', 'peak_paged', 'paged', 'peak_nonpaged', 'nonpaged',
                                                           'pagefile', 'peak_pagefile', 'private'))]
    if _windows_start(pid) is None:   # an ended process somebody still holds a handle of
        return 0
    api = _kernel32()
    api.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]
    handle = api.OpenProcess(0x1000, False, pid)   # query limited information
    if not handle:
        return 0
    try:
        counters = Counters(size=ctypes.sizeof(Counters))
        return counters.private if api.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.size) else 0
    finally:
        api.CloseHandle(handle)


def _windows_machine_memory() -> MachineMemory:
    from ctypes import wintypes

    class Performance(ctypes.Structure):   # PERFORMANCE_INFORMATION, counted in pages
        _fields_ = [('size', wintypes.DWORD),
                    *((name, ctypes.c_size_t) for name in ('commit', 'commit_limit', 'commit_peak', 'ram', 'free_ram', 'cache', 'kernel',
                                                           'kernel_paged', 'kernel_nonpaged', 'page')),
                    ('handles', wintypes.DWORD), ('processes', wintypes.DWORD), ('threads', wintypes.DWORD)]
    api = _kernel32()
    api.K32GetPerformanceInfo.argtypes = [ctypes.c_void_p, wintypes.DWORD]
    now = Performance(size=ctypes.sizeof(Performance))
    if not api.K32GetPerformanceInfo(ctypes.byref(now), now.size):
        raise ctypes.WinError(ctypes.get_last_error())
    return MachineMemory(now.ram * now.page, now.free_ram * now.page, now.commit_limit * now.page, (now.commit_limit - now.commit) * now.page)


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


def _linux_sizes(path: str) -> dict[str, int]:
    """The "Name:  123 kB" lines of a /proc file, in bytes."""
    fields = (line.split() for line in Path(path).read_text(errors='replace').splitlines())
    return {row[0].rstrip(':'): int(row[1]) * 1024 for row in fields if len(row) == 3 and row[2] == 'kB'}


def _linux_memory(pid: int) -> int:
    try:
        sizes = _linux_sizes(f'/proc/{pid}/status')
    except OSError:
        return 0
    return sizes.get('RssAnon', 0) + sizes.get('VmSwap', 0)


def _linux_machine_memory() -> MachineMemory:
    sizes = _linux_sizes('/proc/meminfo')
    ram, free = sizes['MemTotal'], sizes['MemAvailable']
    return MachineMemory(ram, free, ram + sizes.get('SwapTotal', 0), free + sizes.get('SwapFree', 0))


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


def _mac_memory(pid: int) -> int:
    return int(_mac_ps('-o', 'rss=', '-p', str(pid)).strip() or 0) * 1024


def _mac_machine_memory() -> MachineMemory:
    """macOS makes its swap files as it needs them, so only the RAM tells: the commit numbers repeat it."""
    ram = int(subprocess.run(['/usr/sbin/sysctl', '-n', 'hw.memsize'], capture_output=True, text=True).stdout)
    lines = subprocess.run(['/usr/bin/vm_stat'], capture_output=True, text=True).stdout.splitlines()
    page = next(int(word) for word in lines[0].split() if word.isdigit())
    pages = {name: int(count.strip(' .')) for name, _, count in (line.partition(':') for line in lines[1:]) if count.strip(' .').isdigit()}
    free = page * sum(pages.get(name, 0) for name in ('Pages free', 'Pages inactive', 'Pages speculative', 'Pages purgeable'))
    return MachineMemory(ram, free, ram, free)


def _mac_list() -> dict[int, tuple[int, str]]:
    rows = (line.split(maxsplit=2) for line in _mac_ps('-axo', 'pid=,ppid=,comm=').splitlines())
    return {int(row[0]): (int(row[1]), Path(row[2]).name) for row in rows if len(row) == 3}
