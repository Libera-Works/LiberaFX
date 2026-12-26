"""Is the machine quiet enough for a timing? Engines and compilers that run outside every lock, and the load of the CPU and GPU.

A lock only keeps those out who ask for it. An engine whose runner was killed, or a build somebody started by hand, asks nobody:
once a Godot left behind that way ran through a whole series of timings. Nothing here ends a process; it may be the user's."""
import ctypes
import dataclasses
import os
import re
import subprocess
import time
from collections.abc import Iterable
from pathlib import Path

from . import processes

NOT_STARTED, DISTURBED = 75, 76   # exit codes: the timing did not begin, or its numbers are not to be trusted
CPU_LIMIT, GPU_LIMIT = 5.0, 5.0   # percent of the whole machine that others may use before a warning
# Linux cuts the names after 15 letters.
ENGINES = r'godot.*|unrealeditor.*|ue4editor.*|shadercompilewo.*|unrealbuildtool|unrealpak|automationtool|unity|unityshadercom.*'
# Compilers and their servers stay for hours without doing anything; they count while they work.
COMPILERS = (r'cl|link|lib|csc|vbcscompiler|msbuild|dotnet|cmake|ninja|bee_backend|clang(\+\+)?(-\d+)?|clang-cl|lld(-link)?|ld|gcc|g\+\+|cc1(plus)?|'
             r'ispc|fxc|dxc|commentimagesmo.*')


@dataclasses.dataclass
class Stray:
    pid: int
    name: str
    parent: int
    parent_name: str
    command: str

    @property
    def project(self) -> str:
        """What it works on: the project in its command line, else the command line."""
        for pattern in (r'(?:--path|-projectpath)[ =]+("[^"]+"|\S+)', r'("[^"]+\.uproject"|\S+\.uproject)'):
            if found := re.search(pattern, self.command, re.IGNORECASE):
                return found[1].strip('"')
        return ' '.join(self.command.split())[:200] or 'its command line cannot be read'

    def __str__(self) -> str:
        started = processes.started_at(self.pid)
        since = started.astimezone().strftime('%Y-%m-%d %H:%M:%S') if started else '?'
        return f"{self.name} (process {self.pid}, since {since}, parent {self.parent} {self.parent_name or 'that has ended'}): {self.project}"


def _program(name: str) -> str:
    return name.lower().removesuffix('.exe')


def strays(holders: Iterable[int], seconds: float = 1.0) -> list[Stray]:
    """Engines, and compilers at work, that no process in holders started. A process that has ended but is still listed, because
    somebody holds a handle of it, does not count, nor one that hangs
    while it ends: only a restart of the machine clears it, and what it uses is in the load that every timing reports."""
    engines, compilers = ENGINES, COMPILERS
    if only := os.environ.get('LIBERAFX_MEASURE_PROGRAMS'):   # the tests: other people's engines must not disturb them
        engines, compilers = only, r'(?!)'
    parents, names, known = processes.parents(), processes.names(), set(holders)

    def held(pid: int) -> bool:
        seen: set[int] = set()
        while pid and pid not in seen:
            if pid in known:
                return True
            seen.add(pid)
            parent = parents.get(pid, 0)
            # The id of a parent that has ended may belong to somebody else by now: a real parent is not younger.
            if (processes.start_time(parent) or 0.0) > (processes.start_time(pid) or 0.0) + 2:
                return False
            pid = parent
        return False
    running = [pid for pid, name in names.items() if re.fullmatch(f'{engines}|{compilers}', _program(name)) and processes.is_running(pid)
               and not processes.is_ending(pid) and not held(pid)]
    idle = {pid: processes.cpu_seconds(pid) for pid in running if not re.fullmatch(engines, _program(names[pid]))}
    if idle:
        time.sleep(seconds)
    found = []
    for pid in running:
        if pid in idle and processes.cpu_seconds(pid) - idle[pid] < 0.05 * seconds or not processes.is_running(pid):
            continue
        parent = parents.get(pid, 0)
        found.append(Stray(pid, names[pid], parent, names.get(parent, ''), processes.command_line(pid)))
    return found


# --- Load ------------------------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Load:
    cpu: float                # percent of all processors
    gpu: float | None         # percent of the busiest part of a GPU; None where this system does not tell
    busiest: list[str]

    @property
    def high(self) -> bool:
        return self.cpu > CPU_LIMIT or (self.gpu or 0.0) > GPU_LIMIT

    def __str__(self) -> str:
        gpu = 'unknown' if self.gpu is None else f'{self.gpu:.1f} %'
        return f'CPU {self.cpu:.1f} %, GPU {gpu}' + (f" (most: {', '.join(self.busiest)})" if self.busiest else '')


def load(seconds: float = 3.0) -> Load:
    """What the machine does during these seconds, in which the caller does nothing."""
    seconds = float(os.environ.get('LIBERAFX_MEASURE_SAMPLE_SECONDS') or seconds)
    names, gpu = processes.names(), _gpu_counter()
    before, cpu = {pid: processes.cpu_seconds(pid) for pid in names}, _cpu_times()
    began = time.monotonic()
    time.sleep(seconds)
    span, (busy, whole) = time.monotonic() - began, _cpu_times()
    used = {pid: (processes.cpu_seconds(pid) - start) / span / (os.cpu_count() or 1) * 100 for pid, start in before.items() if pid != os.getpid()}
    total = (busy - cpu[0]) / (whole - cpu[1]) * 100 if whole > cpu[1] else 0.0
    whole_gpu, each_gpu = gpu()
    most = [f'{names[pid]} {pid} {percent:.1f} % CPU' for pid, percent in sorted(used.items(), key=lambda item: -item[1])[:3] if percent >= 0.5]
    most += [f"{names.get(pid, '?')} {pid} {percent:.1f} % GPU" for pid, percent in sorted(each_gpu.items(), key=lambda item: -item[1])[:3] if percent >= 0.5]
    return Load(total, whole_gpu, most)


def _cpu_times() -> tuple[float, float]:
    """Busy and whole time of all processors so far, in any unit."""
    if processes.WINDOWS:
        idle, kernel, user = (ctypes.c_ulonglong() for _ in range(3))
        ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
        return float(kernel.value + user.value - idle.value), float(kernel.value + user.value)   # the kernel's time includes idle
    if processes.MAC:
        # No total is at hand without Mach calls; the times of the processes come close.
        return sum(map(processes.cpu_seconds, processes.names())), time.monotonic() * (os.cpu_count() or 1)
    values = [float(value) for value in Path('/proc/stat').read_text().splitlines()[0].split()[1:9]]
    return sum(values) - values[3] - values[4], sum(values)   # idle and waiting for a disk


def _gpu_counter():
    """Begins to count and gives the function that ends it: the load, and each process's part."""
    nothing: tuple[float | None, dict[int, float]] = (None, {})
    try:
        if processes.WINDOWS:
            return _windows_gpu()
    except (OSError, AttributeError):
        return lambda: nothing
    if processes.MAC:
        return lambda: nothing

    def linux() -> tuple[float | None, dict[int, float]]:
        cards = [float(file.read_text()) for file in Path('/sys/class/drm').glob('card*/device/gpu_busy_percent')]
        try:
            said = subprocess.run(['nvidia-smi', '--query-gpu=utilization.gpu', '--format=csv,noheader,nounits'], capture_output=True, text=True, timeout=10)
            cards += [float(line) for line in said.stdout.split('\n') if re.fullmatch(r'\s*\d+\s*', line)]
        except (OSError, subprocess.TimeoutExpired):
            pass
        return (max(cards) if cards else None), {}
    return linux


def _windows_gpu():
    """The counters behind the Task Manager: one for each process and each part ("engine") of a GPU."""
    class Item(ctypes.Structure):   # PDH_FMT_COUNTERVALUE_ITEM_W
        _fields_ = [('name', ctypes.c_wchar_p), ('status', ctypes.c_ulong), ('value', ctypes.c_double)]
    pdh = ctypes.WinDLL('pdh')
    query, counter = ctypes.c_void_p(), ctypes.c_void_p()
    pdh.PdhAddEnglishCounterW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_void_p]
    pdh.PdhCollectQueryData.argtypes = pdh.PdhCloseQuery.argtypes = [ctypes.c_void_p]
    pdh.PdhGetFormattedCounterArrayW.argtypes = [ctypes.c_void_p, ctypes.c_ulong] + [ctypes.c_void_p] * 3
    if pdh.PdhOpenQueryW(None, None, ctypes.byref(query)):
        raise OSError('no performance counters')
    if pdh.PdhAddEnglishCounterW(query, r'\GPU Engine(*)\Utilization Percentage', None, ctypes.byref(counter)) or pdh.PdhCollectQueryData(query):
        pdh.PdhCloseQuery(query)
        raise OSError('no GPU counters')

    def end() -> tuple[float | None, dict[int, float]]:
        try:
            double, size, count = 0x200, ctypes.c_ulong(0), ctypes.c_ulong(0)
            pdh.PdhCollectQueryData(query)
            pdh.PdhGetFormattedCounterArrayW(counter, double, ctypes.byref(size), ctypes.byref(count), None)
            buffer = ctypes.create_string_buffer(size.value)
            if not size.value or pdh.PdhGetFormattedCounterArrayW(counter, double, ctypes.byref(size), ctypes.byref(count), buffer):
                return None, {}
            parts: dict[str, float] = {}
            each: dict[int, float] = {}
            for item in ctypes.cast(buffer, ctypes.POINTER(Item))[:count.value]:
                if (found := re.fullmatch(r'pid_(\d+)_(.*)', item.name or '')) and item.status in (0, 1):   # valid, new
                    parts[found[2]] = parts.get(found[2], 0.0) + item.value
                    each[int(found[1])] = max(each.get(int(found[1]), 0.0), item.value)
            return max(parts.values(), default=0.0), each
        finally:
            pdh.PdhCloseQuery(query)
    return end
