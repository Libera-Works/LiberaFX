"""Processes, for every system: is one running, since when, its children, stopping it.

What differs per system is in the functions _windows_*, _linux_* and _mac_*."""
import contextlib
import ctypes
import dataclasses
import datetime
import os
import re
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


def is_ending(pid: int) -> bool:
    """On Windows: the process was ended, but a thread that hangs in a driver keeps it. Nobody can end it, only a restart of the machine."""
    if not WINDOWS or not is_running(pid):
        return False
    api, code = _kernel32(), ctypes.c_ulong()
    handle = api.OpenProcess(0x1000, False, pid)   # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        return False
    try:
        return bool(api.GetExitCodeProcess(handle, ctypes.byref(code))) and code.value != 259   # STILL_ACTIVE
    finally:
        api.CloseHandle(handle)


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


def command_line(pid: int) -> str:
    """'' when the process is gone or does not let us see it."""
    if WINDOWS:
        return _windows_command(pid)
    try:
        return _mac_ps('-ww', '-o', 'command=', '-p', str(pid)).strip() if MAC else \
            Path(f'/proc/{pid}/cmdline').read_bytes().replace(b'\0', b' ').decode('utf-8', errors='replace').strip()
    except (OSError, subprocess.SubprocessError):
        return ''


# Programs that one run starts and others then use as well: Unity's licences, Unreal's shared data cache and trace server, the
# servers of the compilers. They end by themselves when nobody needs them.
_SHARED = r'unity\.licensing\.client|zenserver|unrealtraceserver|vbcscompiler|mspdbsrv'


def is_shared(pid: int, name: str) -> bool:
    program = name.lower().removesuffix('.exe')
    return bool(re.fullmatch(_SHARED, program)) or program in ('msbuild', 'dotnet') and bool(
        re.search(r'[/-]nodemode|vbcscompiler\.dll|rzc\.dll', command_line(pid), re.IGNORECASE))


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
    return list(_family(root, keep))


def _family(root: int, keep: tuple[str, ...]) -> dict[int, float | None]:
    """tree(), each with its start time: an id alone may be somebody else's a moment later."""
    def listed() -> dict[int, tuple[int, str]]:
        return _windows_list() if WINDOWS else _mac_list() if MAC else _linux_list()
    before = listed()
    children: dict[int, list[int]] = {}
    for pid, (parent, name) in before.items():
        if name not in keep:
            children.setdefault(parent, []).append(pid)
    below = [root]
    for pid in below:
        below += [child for child in children.get(pid, []) if child not in below]
    started = {pid: start_time(pid) for pid in below}
    after = listed()
    moved = {pid for pid in below if pid in before and after.get(pid, before[pid]) != before[pid]}   # the start time may be the new one's
    # A parent's id may be a reused one: a real child is not older than its parent. Linux counts from a boot time that it rounds.
    slack = 0 if WINDOWS else 2
    found = {root: started[root]}
    born = {root: _windows_start(root, ended=True) if WINDOWS else found[root]}   # of one that ended and is still held, too
    for pid in (queue := [root]):
        if born[pid] is None:   # gone, and its id free: whoever names it as parent may mean an earlier process of that id
            continue
        for child in children.get(pid, []):
            since = started[child]
            if child not in found and child not in moved and (since or born[pid]) >= born[pid] - slack:
                found[child], born[child] = since, since or born[pid]
                queue.append(child)
    return found


def stop(pid: int, since: float | None) -> None:
    """Ends one process at once, if it is still the one that started at this time (its start_time() when the caller knew whose it was).
    Windows gives the id of a process that ended to the next one within seconds: an id kept for later may be anybody's. One that is
    gone already is fine. A Popen needs no id: its kill() ends the right one."""
    if not since:
        return
    if WINDOWS:
        _windows_stop(pid, since)
        return
    held = None
    try:
        held = os.pidfd_open(pid) if hasattr(os, 'pidfd_open') else None   # Linux: names this process, also after its end
        now = start_time(pid)
        if now is None or abs(now - since) > 2:
            return
        if held is None:
            os.kill(pid, signal.SIGKILL)
        else:
            signal.pidfd_send_signal(held, signal.SIGKILL)
    except OSError:
        pass
    finally:
        if held is not None:
            os.close(held)


def stop_tree(root: int, keep: tuple[str, ...] = ()) -> None:
    """Ends a process and everything under it, leaves first, so that no child is orphaned before it is stopped. The caller knows that
    the root is his: he has its Popen, or has just compared its start time."""
    for pid, since in reversed(_family(root, keep).items()):
        stop(pid, since)


def stop_left_over(root: int, seconds: float) -> list[str]:
    """What a process that ended (the caller still holds its Popen) left running under it gets so many seconds to end by itself, as a
    crash reporter does, and is then stopped. Programs that others use too (is_shared) go on. Returns the names of the stopped.
    Windows only: elsewhere a child of a process that ended belongs to nobody, and is not found."""
    if not WINDOWS:
        return []
    deadline, found = time.monotonic() + seconds, {}
    while True:
        # Kept from look to look: when one in the middle ends, those under it can no longer be found from the root.
        for top in [root, *found]:
            for pid, since in _family(top, ()).items():
                if pid != root and since and pid not in found and not is_shared(pid, _windows_list().get(pid, (0, ''))[1]):
                    found[pid] = since
        found = {pid: since for pid, since in found.items() if start_time(pid) == since}
        if not found or time.monotonic() >= deadline:
            break
        time.sleep(0.25)
    listed = _windows_list()
    names = [f"{listed.get(pid, (0, '?'))[1]} ({pid})" for pid in found]
    for pid, since in reversed(found.items()):
        stop(pid, since)
    return names


@contextlib.contextmanager
def children_end_with_me() -> Iterator[None]:
    """Inside, whatever ends this process also ends everything it started: an engine lock is free as soon as its holder is gone, and a
    build that runs on would disturb the next holder. Windows: also when this process is killed at once (a job object). Elsewhere
    when it is asked to end (SIGTERM); SIGKILL leaves the children, and the measuring lock finds them (quiet.py). Programs that
    others use too (is_shared) go on, and what is still there at the normal end stays."""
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
    api.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.c_void_p]
    api.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
    api.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    api.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    api.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    api.Process32FirstW.argtypes = api.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.c_void_p]
    return api


def _job_api():
    from ctypes import wintypes
    api = _kernel32()
    api.CreateJobObjectW.restype = api.GetCurrentProcess.restype = wintypes.HANDLE
    api.CreateJobObjectW.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR]
    api.SetInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    api.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p]
    api.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
    api.IsProcessInJob.argtypes = [wintypes.HANDLE, wintypes.HANDLE, ctypes.c_void_p]
    return api


@contextlib.contextmanager
def _windows_job() -> Iterator[None]:
    """A job object knows every process that was started below this one, also below one that has ended. It can end them all, but then
    those too that others use. So a small process of its own (_guard) holds the job and picks, as soon as this one is gone: the
    system closes its input then, however this process ends."""
    from ctypes import wintypes

    class Limits(ctypes.Structure):   # JOBOBJECT_EXTENDED_LIMIT_INFORMATION
        _fields_ = [('process_time', wintypes.LARGE_INTEGER), ('job_time', wintypes.LARGE_INTEGER), ('flags', wintypes.DWORD),
                    ('min_set', ctypes.c_size_t), ('max_set', ctypes.c_size_t), ('active', wintypes.DWORD), ('affinity', ctypes.c_size_t),
                    ('priority', wintypes.DWORD), ('scheduling', wintypes.DWORD), ('io', ctypes.c_ulonglong * 6),
                    ('process_memory', ctypes.c_size_t), ('job_memory', ctypes.c_size_t), ('peak_process', ctypes.c_size_t), ('peak_job', ctypes.c_size_t)]
    api = _job_api()
    job = api.CreateJobObjectW(None, None)
    limits = Limits(flags=0x800)   # breakaway ok: mspdbsrv.exe, which all builds share, leaves by itself
    if not job or not api.SetInformationJobObject(job, 9, ctypes.byref(limits), ctypes.sizeof(limits)):
        raise ctypes.WinError(ctypes.get_last_error())
    os.set_handle_inheritable(job, True)
    hidden = hidden_window()
    hidden['startupinfo'].lpAttributeList = {'handle_list': [job]}
    # Started before this process joins the job, so that it is not in it.
    guard = subprocess.Popen([sys.executable, '-I', str(Path(__file__).resolve()), '--guard', str(int(job))], stdin=subprocess.PIPE,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **hidden)
    os.set_handle_inheritable(job, False)
    try:
        if not api.AssignProcessToJobObject(job, api.GetCurrentProcess()):
            raise ctypes.WinError(ctypes.get_last_error())
        yield
    finally:
        with contextlib.suppress(OSError, subprocess.TimeoutExpired):
            guard.communicate(_DONE, 10)
        api.CloseHandle(job)


_DONE = b'done'


def _guard(job: int) -> None:
    from ctypes import wintypes

    class Members(ctypes.Structure):   # JOBOBJECT_BASIC_PROCESS_ID_LIST
        _fields_ = [('assigned', wintypes.DWORD), ('listed', wintypes.DWORD), ('ids', ctypes.c_size_t * 4096)]
    if sys.stdin.buffer.read() == _DONE:
        return
    api = _job_api()
    for _ in range(100):   # until nobody who was about to start another one is left
        members = Members()
        if not api.QueryInformationJobObject(job, 3, ctypes.byref(members), ctypes.sizeof(members), None):
            return
        held = _held_members(api, job, members.ids[:members.listed])
        try:
            called, above = names(), parents()

            def stays(pid: int) -> bool:
                seen: set[int] = set()
                while pid in held and pid not in seen:
                    if is_shared(pid, called.get(pid, '')):
                        return True
                    seen.add(pid)
                    pid = above.get(pid, 0)
                return False
            ending = [handle for pid, handle in held.items() if not stays(pid)]
            for handle in ending:
                api.TerminateProcess(handle, _STOPPED)
        finally:
            for handle in held.values():
                api.CloseHandle(handle)
        if not ending:
            return
        time.sleep(0.05)


def _held_members(api, job: int, ids: list[int]) -> dict[int, int]:
    """A handle for each of these processes that runs and is in the job. An id belongs to nobody else while a handle is open, so what is
    read about it and what is done to it later means the same process."""
    from ctypes import wintypes
    held = {}
    for pid in ids:
        handle = api.OpenProcess(_MAY_STOP, False, pid)
        if not handle:
            continue
        inside = wintypes.BOOL()
        if api.GetProcessId(handle) == pid and api.WaitForSingleObject(handle, 0) != 0 and api.IsProcessInJob(handle, job, ctypes.byref(inside)) and inside:
            held[pid] = handle
        else:
            api.CloseHandle(handle)
    return held


_MAY_STOP = 0x1 | 0x1000 | 0x100000   # terminate, query limited information, synchronize
_STOPPED = int(signal.SIGTERM)   # the exit code of what is ended from here


def _windows_stop(pid: int, since: float) -> None:
    api = _kernel32()
    handle = api.OpenProcess(_MAY_STOP, False, pid)
    if not handle:
        return
    try:
        if _handle_start(api, handle, pid) == since:
            api.TerminateProcess(handle, _STOPPED)
    finally:
        api.CloseHandle(handle)


def _windows_command(pid: int) -> str:
    from ctypes import wintypes

    class Text(ctypes.Structure):   # UNICODE_STRING, in front of its text
        _fields_ = [('length', wintypes.USHORT), ('room', wintypes.USHORT), ('text', ctypes.c_void_p)]
    api, native = _kernel32(), ctypes.WinDLL('ntdll')
    native.NtQueryInformationProcess.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.ULONG, ctypes.c_void_p]
    handle = api.OpenProcess(0x1000, False, pid)   # query limited information
    if not handle:
        return ''
    try:
        buffer = ctypes.create_string_buffer(0x10000 + ctypes.sizeof(Text))
        if native.NtQueryInformationProcess(handle, 60, buffer, ctypes.sizeof(buffer), None):   # ProcessCommandLineInformation
            return ''
        found = Text.from_buffer(buffer)
        return ctypes.wstring_at(found.text, found.length // 2) if found.text else ''
    finally:
        api.CloseHandle(handle)


def _windows_start(pid: int, ended: bool = False) -> float | None:
    """ended: also of a process that has ended, while somebody holds a handle of it."""
    api = _kernel32()
    query_limited_information, synchronize, access_denied = 0x1000, 0x100000, 5
    handle = api.OpenProcess(query_limited_information | synchronize, False, pid)
    if not handle:
        return 0.0 if ctypes.get_last_error() == access_denied else None
    try:
        return _handle_start(api, handle, pid, ended)
    finally:
        api.CloseHandle(handle)


def _handle_start(api, handle: int, pid: int, ended: bool = False) -> float | None:
    from ctypes import wintypes
    # An ended process can still be opened while somebody holds a handle of it: its handle is signalled then (0).
    # OpenProcess also rounds ids down to a multiple of four.
    if api.GetProcessId(handle) != pid or not ended and api.WaitForSingleObject(handle, 0) == 0:
        return None
    created, *others = (wintypes.FILETIME() for _ in range(4))
    if not api.GetProcessTimes(handle, created, *others):
        return 0.0
    ticks = (created.dwHighDateTime << 32) + created.dwLowDateTime   # 100 ns since 1601
    return ticks / 1e7 - 11644473600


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


if __name__ == '__main__' and sys.argv[1:2] == ['--guard']:
    _guard(int(sys.argv[2]))
