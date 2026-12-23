"""The queue in front of a machine-wide lock (engine_lock.py): who waits longest is served first.

A waiting job draws a ticket, a file in the lock folder: <lock>.<number>.s<slots>.<process id>.<start of the process in ms>.ticket.
The name says everything, so a ticket is there completely or not at all, and older copies of the tools, which look for *.lock only,
do not see it. The number is one more than the highest there. Two jobs that draw at the same moment may get the same one; then the
process id decides. A ticket orders the jobs, it gives no right to a slot: that is still the lock file, which only one can create.

A ticket counts while its process runs and looks at the queue. Whoever sees one of a process that is gone removes it. A process that
runs but has not touched its ticket for SILENT seconds (it is suspended, or stuck in its output) is passed; its ticket stays. A job
that could not use the slot now, as it waits for something else too, steps aside: it is passed in the same way until it looks again."""
import contextlib
import os
import re
import time
from pathlib import Path
from typing import NamedTuple

from . import processes

SILENT = 120
_NAME = re.compile(r'.+\.(\d+)\.s(\d+)\.(\d+)\.(\d+)\.ticket')


class Ticket(NamedTuple):
    """Sorted: the one that is served first comes first."""
    number: int
    pid: int
    start: int   # ms; 0: unknown
    slots: int   # how many slots its process counts
    path: Path


def _read(path: Path) -> Ticket | None:
    fields = _NAME.fullmatch(path.name)
    if not fields:
        return None
    number, slots, pid, start = map(int, fields.groups())
    return Ticket(number, pid, start, slots, path)


def _tickets(folder: Path, name: str) -> list[Ticket]:
    return sorted(filter(None, map(_read, folder.glob(f'{name}.*.ticket'))))


def _runs(ticket: Ticket) -> bool:
    started = processes.start_time(ticket.pid)
    # The other start: the process id was given to another process since.
    return started is not None and not (started and ticket.start and abs(started - ticket.start / 1000) >= 2)


def draw(folder: Path, name: str, slots: int, record: bytes) -> Ticket:
    """The last place in the queue. record: what the file holds, for people."""
    pid = os.getpid()
    start = round((processes.start_time(pid) or 0) * 1000)
    number = max((ticket.number for ticket in _tickets(folder, name)), default=0) + 1
    while True:
        path = folder / f'{name}.{number}.s{slots}.{pid}.{start}.ticket'
        try:
            with open(path, 'xb') as file:
                file.write(record)
            return Ticket(number, pid, start, slots, path)
        except FileExistsError:   # of another thread of this process
            number += 1


def waiting(folder: Path, name: str) -> list[Ticket]:
    """The living tickets, the oldest first. Removes those of processes that are gone."""
    found = []
    for ticket in _tickets(folder, name):
        with contextlib.suppress(OSError):   # it was given back, or somebody reads it: next time
            if not _runs(ticket):
                ticket.path.unlink()
            elif time.time() - ticket.path.stat().st_mtime < SILENT:
                found.append(ticket)
    return found


def look(mine: Ticket) -> tuple[list[Ticket], int]:
    """The tickets before mine, and how many jobs wait in all."""
    with contextlib.suppress(OSError):
        os.utime(mine.path)
    others = [ticket for ticket in waiting(mine.path.parent, mine.path.name.split('.')[0]) if ticket.path != mine.path]
    return [ticket for ticket in others if ticket < mine], len(others) + 1


def step_aside(mine: Ticket) -> None:
    with contextlib.suppress(OSError):
        os.utime(mine.path, (1, 1))


def pause(before: int, all_waiting: int, slots: int) -> float:
    """Seconds until the next try. Copies from before the tickets try every 5 seconds, and whoever looks first after a release gets the
    slot. The front of the queue therefore tries as often as all of the queue together would have: beside older copies each waiting
    job, of either kind, keeps the same chance, and those with a ticket use theirs in order."""
    return max(5 / all_waiting, 0.25) if before < slots else 5
