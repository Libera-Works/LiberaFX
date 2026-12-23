"""Memory for the engine runs: wait_for_memory() before one starts, and MemoryWatch while it runs (for engine_run.wait(watch=...)).

Once a test used up the whole machine (94 GB), and everything else on it went down too. The watch notes the process's size
every second together with the test that runs, and when the machine is nearly out of memory it ends the run: only the process
the runner started, with a message that names the test and the size. The whole curve goes to a CSV file."""
import collections
import dataclasses
import os
import time
from collections.abc import Callable
from pathlib import Path

from . import engine_lock, processes

GB = 1024 ** 3
# What a run of the engine holds at its peak, in GB; see "Memory" in docs/design/local-ci.md for where the numbers come from.
USUAL_PEAK = {'unreal': 15, 'unity': 5, 'godot': 3}
LONGEST_WAIT = 'LIBERAFX_MEMORY_WAIT_SECONDS'   # default 20 minutes; 0: do not look
STOPPED = 'stopped because the machine was nearly out of memory'   # the local CI knows such a run by these words
OWN_FAULT = 'far more than usual'                                  # and by these, that the engine itself took the memory
_POLL = 5


def low_limit(total: int, gigabytes: int, share: int) -> int:
    """How much must stay free: the fixed size, or a share of the total on a smaller machine."""
    return min(gigabytes * GB, total // share)


def size(count: int) -> str:
    return f'{count / GB:.1f} GB'


def least_free(machine: processes.MachineMemory) -> tuple[int, int]:
    """The RAM and the commit that must stay free while an engine runs."""
    return low_limit(machine.ram, 6, 16), low_limit(machine.commit, 14, 8)


def largest_holders(count: int = 5) -> str:
    """The programs that hold the most, all processes of one name together: a hundred idle build nodes are small one by one."""
    held, number = collections.Counter(), collections.Counter()
    for pid, name in processes.names().items():
        held[name] += processes.memory(pid)
        number[name] += 1
    return ', '.join(f'{name} {size(used)}' + (f' in {number[name]} processes' if number[name] > 1 else '') for name, used in held.most_common(count))


def usual_peak(engine: str, tests: str = '') -> int:
    """In GB. tests: the filter of an Unreal run. An editor holds about 7 GB with its first test, and each test leaves some of its memory
    behind; a run that names its tests needs less than the whole suite."""
    names = [name for name in tests.split('+') if name]
    whole = not names or any(name.startswith('StartsWith:') for name in names)
    return USUAL_PEAK[engine] if whole else min(USUAL_PEAK[engine], 8 + (len(names) + 1) // 2)


def longest_wait() -> float:
    return float(os.environ.get(LONGEST_WAIT) or 20 * 60)


def room(peak: int) -> tuple[bool, str]:
    """Is there memory for this peak (GB) above what must stay free, and what is free and needed, in words."""
    machine = processes.machine_memory()
    ram, commit = least_free(machine)
    ram, commit = ram + low_limit(machine.ram, peak, 4), commit + low_limit(machine.commit, peak, 4)
    return (machine.free_ram >= ram and machine.free_commit >= commit,
            f'{size(machine.free_ram)} of RAM and {size(machine.free_commit)} of commit are free, it needs {size(ram)} and {size(commit)}')


def wait_for_memory(engine: str, peak: int = 0) -> None:
    """Before an engine starts: waits until the machine has room for its peak (GB, default the usual one) above what must stay free. It only looks and
    never ends a process. After the longest wait the run goes on, and MemoryWatch stops an editor if it comes to that."""
    longest = longest_wait()
    if longest <= 0:
        return
    begun, told, peak = time.monotonic(), False, peak or USUAL_PEAK[engine]
    while True:
        enough, free = room(peak)
        waited = time.monotonic() - begun
        if enough:
            if told:
                engine_lock.write_wait('memory', engine, waited)
                print(f'Memory: enough for {engine} after {waited:.0f} s ({free}).', flush=True)
            return
        if waited >= longest:
            engine_lock.write_wait('memory', engine, waited)
            print(f'Memory: still too little for {engine} after {waited:.0f} s ({free}); it starts all the same. If it is stopped or crashes now, '
                  f'look at the memory of the machine first, not at the test. Most is held by {largest_holders()}.', flush=True)
            return
        if not told:
            print(f'Memory: {engine} waits, at most {longest:.0f} s: {free}. '
                  f'Most is held by {largest_holders()}.', flush=True)
            told = True
        time.sleep(min(_POLL, longest - waited))


@dataclasses.dataclass
class MemoryWatch:
    pid: int
    current_test: Callable[[], str]
    curve: Path
    engine: str = 'unreal'
    peak: int = 0
    peak_test: str = ''
    started: float = dataclasses.field(default_factory=time.monotonic)

    def __post_init__(self) -> None:
        self.curve.write_text('seconds,process GB,free RAM GB,free commit GB,test\n', encoding='utf-8')

    def __call__(self) -> str:
        """One sample. Returns why the run must end, or ''."""
        used, machine, test = processes.memory(self.pid), processes.machine_memory(), self.current_test()
        if used > self.peak:
            self.peak, self.peak_test = used, test
        with open(self.curve, 'a', encoding='utf-8') as file:
            file.write(f'{time.monotonic() - self.started:.0f},{used / GB:.2f},{machine.free_ram / GB:.2f},{machine.free_commit / GB:.2f},{test}\n')
        ram, commit = least_free(machine)
        if machine.free_ram >= ram and machine.free_commit >= commit:
            return ''
        usual = USUAL_PEAK[self.engine] * GB
        return (f'{STOPPED} ({size(machine.free_ram)} of RAM and {size(machine.free_commit)} of commit free): '
                f'the process held {size(used)} in {test or "no test yet"}' + (f', {OWN_FAULT} ({size(usual)})' if used > 2 * usual else ''))

    def summary(self) -> str:
        return f'{size(self.peak)} in {self.peak_test or "no test"}'
