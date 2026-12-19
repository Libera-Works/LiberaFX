"""Watches the memory of one engine process that a runner started, for engine_run.wait(watch=...).

Once a test used up the whole machine (94 GB), and everything else on it went down too. The watch notes the process's size
every second together with the test that runs, and when the machine is nearly out of memory it ends the run: only the process
the runner started, with a message that names the test and the size. The whole curve goes to a CSV file."""
import dataclasses
import time
from collections.abc import Callable
from pathlib import Path

from . import processes

GB = 1024 ** 3


def low_limit(total: int, gigabytes: int, share: int) -> int:
    """How much must stay free: the fixed size, or a share of the total on a smaller machine."""
    return min(gigabytes * GB, total // share)


def size(count: int) -> str:
    return f'{count / GB:.1f} GB'


@dataclasses.dataclass
class MemoryWatch:
    pid: int
    current_test: Callable[[], str]
    curve: Path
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
        if (machine.free_ram >= low_limit(machine.ram, 6, 16) and machine.free_commit >= low_limit(machine.commit, 14, 8)):
            return ''
        return (f'stopped because the machine was nearly out of memory ({size(machine.free_ram)} of RAM and {size(machine.free_commit)} of commit '
                f'free): the process held {size(used)} in {test or "no test yet"}')

    def summary(self) -> str:
        return f'{size(self.peak)} in {self.peak_test or "no test"}'
