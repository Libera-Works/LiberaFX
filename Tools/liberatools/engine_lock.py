"""Machine-wide locks for heavy engine work (engine test runs, compiling, packaging), counted per engine (#269).

Several AIs or people working on one machine take a slot of the engine they use. Each engine has a number of slots: Unity 2,
Unreal 1, Godot 1 by default (LIBERAFX_ENGINE_SLOTS, e.g. 'unity=2,unreal=1,godot=1'). Correctness runs (pass/fail) may share
the machine: two Unity runs, each in its own project copy and work folder, run side by side. Jobs on different engines also
run side by side. exclusive=True takes every slot of the engine (a job that writes something the others read, such as the
Unity template build).

Compiling is no engine run: a compile (an engine's plugin with CMake or Build.bat, the packaging of the Unreal plugin) takes a slot
of 'compile' (2 by default, 'compile=2' in the same variable) and never one of an engine, so that no test waits for a compiler.
Use compiling(). An Unreal build needs 'unreal-build' (one at a time) as well and takes both at once: while it cannot have the one it does
not hold the other, and keeps its place in both queues. The build tool of an engine works for one at a time anyway: Build.bat -WaitMutex
waits for the other, with a slot in its hand, and the one that RunUAT starts fails. The local CI does not wait behind agents
(compiles_first()): one compile slot more is for it alone, and it is the next in 'unreal-build'. A job that counts more compile slots than
the usual two, too, leaves those above them free while the CI waits to compile.
A build of the Unreal plugin first waits for memory, as an engine run does, and holds nothing meanwhile (_short_of_memory()). After
MEMORY_PATIENCE seconds that of the CI goes into the queue file of 'compile': agents start no compile before it.

Test suites that need no engine run under 'tests' (2 slots, the second one only while there is memory: has_room()), so that they do not keep others
from compiling. When a step of a compile job asks for 'tests', the compile slot of that job is given back at once: it has built. So nobody waits for 'tests' with a compile slot in the hand, and 'tests' and 'compile' cannot wait for each other.

One .NET build that only answers "does it compile?" runs under 'check' (2 slots, the second one only while there is memory), beside the compile slots: a missing
using need not wait an hour for one. Invoke-WithEngineLock.py ends it after CHECK_MINUTES.

Who waits longest is served first: a waiting job draws a numbered ticket (lock_queue.py) and takes a slot only when no living older
ticket counts that slot too. So the slot that only the CI counts is free for it, whoever waits for the common ones. An exclusive job
goes into its queue file (<engine>.wait.lock) when its turn comes, and the Unreal build of the CI into that of 'unreal-build' at once. A step of a running job
that takes its slot while others wait for a measurement passes them, as the measurement waits for that very step.

Timings need a quiet machine: 'measure' is a separate lock. enter('measure', ...) takes it, then waits until no other process
holds an engine slot or a build-<hash> lock; while it is held, no other process can take an engine slot or a build lock (the
measuring process and its children can). Anything that reports ms per frame (Benchmark.*, Measure-VmBaseline,
Tools/Benchmarks) runs under it. A measuring job that still waits for running jobs after drain_minutes (default 5,
LIBERAFX_MEASURE_DRAIN_MINUTES) gives the lock back, so queued engine jobs can run, and takes it again after retry_minutes
(default 2, LIBERAFX_MEASURE_RETRY_MINUTES, doubling up to 16): a long suite cannot keep every engine waiting behind one
measurement. Each give-back doubles the next drain time, and after max_give_backs (default 3, LIBERAFX_MEASURE_MAX_GIVEBACKS)
the measuring job keeps the lock until the machine is quiet: running jobs end (new ones wait), so a busy machine cannot starve
a measurement. A step of a running job (a process started by a holder of an engine slot or build lock) takes its slot even
while a measurement waits, since the measurement is waiting for that very job to end.

    locks = EngineLocks()
    with locks.held('unreal', 'Unreal tests of #153'):
        ...                                   # or locks.enter(...): the lock also frees itself when this process ends

A slot is a file created atomically in the lock folder (<engine>.lock is slot 1, <engine>.slot<k>.lock slot k):
LIBERAFX_LOCK_DIR, else .locks in the test workspace, else <temp>/liberafx-locks. It records the holder's process id, purpose,
user and start time. A lock whose process is gone is stale and is removed automatically. The same process may enter again;
only its outermost exit releases the lock. A child process started by the holder shares the lock
(LIBERAFX_ENGINE_LOCK_OWNER_<ENGINE> carries the owner's process id) instead of waiting on its parent. Waiting prints who
holds the lock once a minute. When LIBERAFX_LOCK_WAIT_LOG names a file, each enter appends one JSON line
{engine, purpose, waitSeconds} to it (Select-Tests reads it). When LIBERAFX_LOCK_GIVE_UP names a file, a wait ends with GivenUp as
soon as that file is there: the local CI's way to withdraw a request whose job still waits (a job that has its lock goes on).

The files, their fields and the order of the steps are those of the old Tools/EngineLock.psm1, which older checkouts still
use: docs/design/python-scripts.md."""
import contextlib
import datetime
import getpass
import json
import os
import re
import socket
import time
from pathlib import Path

from . import lock_queue, memory_watch, paths, processes, quiet

ENGINES = ('unreal', 'unity', 'godot')
COMPILE, UNREAL_BUILD, TESTS, CHECK = 'compile', 'unreal-build', 'tests', 'check'
NAMES = (*ENGINES, COMPILE, UNREAL_BUILD, TESTS, CHECK, 'measure')   # and build-<hash>
FIRST, MOST_SLOTS = 'LIBERAFX_COMPILES_FIRST', 8
MEMORY_PATIENCE = 5 * 60
NEEDS_GB = {TESTS: 20, CHECK: 18}   # free commit for the last slot of these: a test run takes 6, one .NET build 3 to 4, and 14 stay free
UNREAL_BUILD_GB = 28   # what a build of the Unreal plugin holds at its peak
DEFAULT_SLOTS = {'unity': 2, 'unreal': 1, 'godot': 1, COMPILE: 2, TESTS: 2, CHECK: 2}
MEASURE_OWNER = 'LIBERAFX_ENGINE_LOCK_OWNER_MEASURE'

# Tools/Test-EngineLockSlots.py replaces these two in the processes it starts.
_now = time.time
_sleep = time.sleep


class LockTimeout(Exception):
    """The lock did not come free in time. The local CI looks for the messages: such a run says nothing about the code."""


class GivenUp(LockTimeout):
    """Nobody wants the lock any more (LIBERAFX_LOCK_GIVE_UP)."""


class NotQuiet(LockTimeout):
    """The measuring lock was free, but an engine that asked for no lock went on running."""


# --- Names and files -------------------------------------------------------------------------------------------
def slot_count(name: str) -> int:
    """How many processes may hold this lock at once. build-<hash>, unreal-build and measure: 1."""
    if name not in DEFAULT_SLOTS:
        return 1
    count = DEFAULT_SLOTS[name]
    for pair in re.split('[,;]', os.environ.get('LIBERAFX_ENGINE_SLOTS', '')):
        engine, _, value = pair.partition('=')
        if engine.strip().lower() == name and value.strip().isdecimal() and 1 <= int(value) <= MOST_SLOTS:
            count = int(value)
    return count


def compiles_first() -> dict[str, str]:
    """The variables for a process whose compiles must not wait behind those of everybody else: a slot that only it knows of, tried
    after the common ones, and the first place in the queue of the Unreal builds."""
    slots = os.environ.get('LIBERAFX_ENGINE_SLOTS', '')
    return {FIRST: '1', 'LIBERAFX_ENGINE_SLOTS': f'{slots},{COMPILE}={min(slot_count(COMPILE) + 1, MOST_SLOTS)}'.lstrip(',')}


def _wanted_room(name: str) -> float | None:
    """The file <name>.room in the lock folder holds another number of GB than the usual one; a waiting job reads it at each try, so a
    very large one closes the way."""
    try:
        return float(lock_path(name).with_name(f'{name}.room').read_text())
    except (OSError, ValueError):
        return None


def has_room(name: str) -> bool:
    """Is there memory for the last slot of this lock, also when the Unreal build that runs has taken all it needs? One of an agent that waits looks at
    the memory itself; that of the CI may come from a copy that does not."""
    wanted = _wanted_room(name)
    wanted = NEEDS_GB[name] if wanted is None else wanted
    free = processes.machine_memory().free_commit / 2 ** 30
    if building := holders(UNREAL_BUILD):
        held = sum(processes.memory(pid) for pid in processes.tree(building[0]['pid'])) / 2 ** 30
        free -= max(0, UNREAL_BUILD_GB - held)
    elif holder_alive(read_lock(lock_path(f'{UNREAL_BUILD}.wait'))):
        free -= UNREAL_BUILD_GB
    return free >= wanted


def lock_folder() -> Path:
    given = os.environ.get('LIBERAFX_LOCK_DIR')
    return Path(given) if given else paths.workspace_or_temp('.locks', 'liberafx-locks')


def resolve_name(engine: str) -> str:
    name = engine.strip().lower()
    # build-<hash>: Select-Tests' per-checkout / per-work-folder build lock (one run at a time per folder).
    if name not in NAMES and not re.fullmatch('build-[0-9a-f]{16}', name):
        raise ValueError(f"Unknown engine lock '{engine}'; use one of: {', '.join(NAMES)} (or build-<hash>).")
    return name


def lock_path(name: str) -> Path:
    folder = lock_folder()
    folder.mkdir(parents=True, exist_ok=True)
    return folder / f'{name}.lock'


def slot_path(name: str, slot: int) -> Path:
    return lock_path(name if slot <= 1 else f'{name}.slot{slot}')


def lock_files() -> list[Path]:
    """Every lock file in the lock folder: engine slots, build-<hash>, measure and the old 'engine' lock."""
    return sorted(lock_folder().glob('*.lock'))


def owner_variable(name: str) -> str:
    return f'LIBERAFX_ENGINE_LOCK_OWNER_{name.upper()}'


def read_lock(path: Path) -> dict | None:
    """The record in a lock file; None when it is gone, cannot be read just now or is not written yet."""
    try:
        record = json.loads(path.read_text(encoding='utf-8-sig'))
        return {**record, 'pid': int(record['pid'])}
    except (OSError, ValueError, KeyError, TypeError):
        return None


def _create(path: Path, record: bytes) -> bool:
    """Writes a lock file that must not exist yet; False when it does (or is just being deleted: Windows says no access)."""
    for _ in range(20):
        try:
            handle = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, 'O_BINARY', 0))
        except FileExistsError:
            return False
        except PermissionError:
            if path.exists():
                return False
            time.sleep(0.05)
            continue
        try:
            os.write(handle, record)
        finally:
            os.close(handle)
        return True
    raise PermissionError(f'The lock file cannot be written: {path}')


def _same_start(holder: dict, started: float) -> bool:
    """False when the process id was reused: the holder started before the process that now has its id."""
    recorded = holder.get('processStart')
    if not recorded or not started:
        return True
    try:
        return abs(datetime.datetime.fromisoformat(str(recorded)).timestamp() - started) < 2
    except ValueError:
        return True


def holder_alive(holder: dict | None) -> bool:
    started = processes.start_time(holder['pid']) if holder else None
    return started is not None and _same_start(holder, started)


def holders(engine: str = '') -> list[dict]:
    """Who holds an engine's lock, with 'engine' and 'slot'; empty when it is free. Without engine: every held lock."""
    names = [resolve_name(engine)] if engine else NAMES
    found = []
    for name in names:
        for slot in range(1, MOST_SLOTS + 1):   # another process may count more slots than this one
            holder = read_lock(slot_path(name, slot))
            if holder_alive(holder):
                found.append({**holder, 'engine': name, 'slot': slot})
    return found


def idle_minutes(builder: dict) -> float | None:
    """How long a holder of 'unreal-build' has it without a compile slot; None when it, or a process above it, has one. Copies from before
    2026-12-23 take 'unreal-build' first and then wait for the slot."""
    parents, above, pid = processes.parents(), set(), builder['pid']
    while pid and pid not in above:
        above.add(pid)
        pid = parents.get(pid)
    if any(holder['pid'] in above for holder in holders(COMPILE)):
        return None
    try:
        return max(0.0, time.time() - lock_path(UNREAL_BUILD).stat().st_mtime) / 60   # older copies do not write when they got it
    except OSError:
        return None


def waiting(engine: str) -> list[dict]:
    """Who waits for a lock, the next one first; copies of this module from before the tickets are not among them."""
    return [{'pid': ticket.pid, **(read_lock(ticket.path) or {})} for ticket in lock_queue.waiting(lock_folder(), resolve_name(engine))]


def without_ticket() -> list[tuple[int, str]]:
    """The processes of Invoke-WithEngineLock.py that hold no lock and stand in no queue, with their command lines: they come from
    copies of before the tickets, or have only just started. Other programs with such a copy cannot be told from those that do not wait."""
    known = holder_ids() | {ticket.pid for ticket in lock_queue.waiting(lock_folder(), '*')} | {os.getpid()}
    parents, found = processes.parents(), []
    above = {parents.get(pid) for pid in known}
    while more := {parents.get(pid) for pid in above} - above:   # a job that gave its compile slot back and has a step in 'tests'
        above |= more
    for pid, name in processes.names().items():
        if pid in known | above or not name.lower().startswith('py') or parents.get(pid) in known or not processes.is_running(pid):
            continue
        words = processes.command_line(pid).split(' -- ')[0]
        if 'Invoke-WithEngineLock.py' in words and '--status' not in words:
            found.append((pid, words))
    return found


def _is_of_ci(pid: int, parents: dict[int, int]) -> bool:
    """Is it below a runner of the local CI?"""
    seen: set[int] = set()
    while pid and pid not in seen:
        if re.search(r'LocalCi\.py"? run\b', processes.command_line(pid)):
            return True
        seen.add(pid)
        pid = parents.get(pid, 0)
    return False


def ci_waits_to_compile() -> bool:
    """Also for one with a copy of before the tickets, when it waits in Invoke-WithEngineLock.py."""
    if any(job.get('first') for job in waiting(COMPILE)) or holder_alive(read_lock(lock_path(f'{UNREAL_BUILD}.wait'))):
        return True
    parents = processes.parents()
    return any(re.search(rf'--engine {COMPILE}\b', words) and _is_of_ci(pid, parents) for pid, words in without_ticket())


def _user_name() -> str:
    try:
        return getpass.getuser()
    except (OSError, ImportError, KeyError):   # no variable and no account entry
        return '?'


def _number(variable: str, default: float) -> float:
    return float(os.environ.get(variable) or default)


def _iso(moment: datetime.datetime) -> str:
    return moment.isoformat(timespec='microseconds').replace('+00:00', 'Z')


def _written(record: dict) -> bytes:
    return json.dumps(record, ensure_ascii=False, separators=(',', ':')).encode()


def since(holder: dict) -> str:
    """'started' is when the job asked for the lock, also in the files of older copies, which do not say when they got it."""
    asked = holder.get('started')
    return f"holding since {holder['heldSince']}, waiting since {asked}" if holder.get('heldSince') else f'asked at {asked}'


def holder_ids() -> set[int]:
    """Every process that holds a lock of any kind: what they started is accounted for."""
    return {holder['pid'] for path in lock_files() if holder_alive(holder := read_lock(path))}


def _describe(holder: dict | None) -> str:
    return f"process {holder['pid']}, {holder.get('purpose')}" if holder else 'an unreadable lock file'


class EngineLocks:
    """The locks of this process."""

    def __init__(self, say=None):
        self.pid = os.getpid()
        self.say = say or (lambda text: print(text, flush=True))
        self._started = processes.start_time(self.pid)
        self._depth: dict[str, int] = {}
        self._slots: dict[str, list[int]] = {}
        self._tickets: dict[str, lock_queue.Ticket] = {}
        self._variables: dict[str, str | None] = {}   # the owner variables before this process took the lock
        self._last_report = float('-inf')
        self._memory_told = False
        self._short_since: float | None = None        # an Unreal build waits for memory since then
        self.disturbed: list[quiet.Stray] = []        # engines outside every lock when this process stopped measuring

    # --- Who holds what --------------------------------------------------------------------------------------
    def _is_own(self, holder: dict | None) -> bool:
        return bool(holder) and holder['pid'] == self.pid and _same_start(holder, self._started)

    def _is_starters(self, holder: dict | None, variable: str) -> bool:
        """The process that started this one holds it (the owner variable carries its id)."""
        owner = os.environ.get(variable, '')
        return (bool(holder) and holder['pid'] != self.pid and owner.isdecimal() and holder['pid'] == int(owner)
                and holder_alive(holder))

    def _is_mine(self, holder: dict | None, variable: str) -> bool:
        return self._is_own(holder) or self._is_starters(holder, variable)

    def _other_measurement(self) -> dict | None:
        """The measuring lock's holder when another process (not this one or the process that started it) holds it."""
        holder = read_lock(lock_path('measure'))
        return holder if holder_alive(holder) and not self._is_mine(holder, MEASURE_OWNER) else None

    @staticmethod
    def _job_locks() -> list[tuple[str, str, dict]]:
        """File name, engine and record of every engine slot and build lock. A queued exclusive job holds no slot yet."""
        found = []
        for path in lock_files():
            leaf = path.name.removesuffix('.lock')
            base = leaf.split('.')[0]
            holder = None if base == 'measure' or leaf.endswith('.wait') else read_lock(path)
            if holder:
                found.append((leaf, base, holder))
        return found

    def _in_running_job(self) -> bool:
        """This process was started by a process that holds an engine slot or a build lock (a step of a job that was
        already running), or holds one itself and takes another: the measuring lock waits for that job to end, so the job
        must not wait for it."""
        return any(self._depth.values()) or any(self._is_starters(holder, owner_variable(base)) for _, base, holder in self._job_locks())

    def _other_jobs(self) -> list[str]:
        """Live holders of engine slots and build locks that are not this process or its starter (for measure)."""
        return [f"{leaf} (process {holder['pid']}, {holder.get('purpose')})" for leaf, base, holder in self._job_locks()
                if holder_alive(holder) and not self._is_mine(holder, owner_variable(base))]

    # --- Taking and giving back ------------------------------------------------------------------------------
    def _remove_file(self, path: Path) -> None:
        """Removes a lock file. A waiter that reads the file at that moment blocks the delete on Windows; without the retry
        the release would fail silently and the lock stay held until this process ends."""
        for _ in range(600):
            try:
                path.unlink(missing_ok=True)
                return
            except PermissionError:
                time.sleep(0.05)
        self.say(f'WARNING: The engine lock file could not be removed: {path}')

    def _remove_stale(self, path: Path, seen: dict) -> None:
        # Another waiter may have replaced the file since it was read.
        if read_lock(path) == seen:
            with contextlib.suppress(OSError):
                path.unlink()

    def _give_back(self, name: str, taken: list[int]) -> None:
        for slot in taken:
            # An exclusive job counts the slot of the process that started it as taken; that file is not its own.
            if self._is_own(read_lock(slot_path(name, slot))):
                self._remove_file(slot_path(name, slot))
        taken.clear()

    def _give_starters_compile_back(self) -> None:
        """That process sees at its end that the slot is not its own any more, also with an older copy."""
        for slot in range(1, MOST_SLOTS + 1):
            holder = read_lock(slot_path(COMPILE, slot))
            if self._is_starters(holder, owner_variable(COMPILE)):
                self._remove_file(slot_path(COMPILE, slot))
                self.say(f"Engine lock 'compile' given back for process {holder['pid']}: what follows are tests.")

    def _give_ticket_back(self, name: str) -> None:
        if name in self._tickets:
            self._remove_file(self._tickets.pop(name).path)

    def _leave_queue(self, name: str) -> None:
        self._give_ticket_back(name)
        if self._is_own(read_lock(lock_path(f'{name}.wait'))):
            self._remove_file(lock_path(f'{name}.wait'))

    def enter(self, engine: str, purpose: str, *, timeout_minutes: float = 240, exclusive: bool = False,
              drain_minutes: float | None = None, retry_minutes: float | None = None, max_give_backs: int | None = None, also: str = '') -> int:
        """Waits until a slot of the engine is free (every slot with exclusive), then takes it for this process. 'measure'
        takes the quiet-machine lock and then waits for every other engine and build job to end. drain_minutes: how long to
        wait for running jobs before giving the lock back; retry_minutes: the first pause before taking it again;
        max_give_backs: give-backs before the lock is kept until the machine is quiet. also: a lock of one slot that is taken at
        the same moment; neither is held while the other is not free. Returns the holder's process id:
        this process, or the one that started it and holds the lock already."""
        name = resolve_name(engine)
        if self._depth.get(name):
            self._depth[name] += 1
            return self.pid
        begin = _now()
        taken: list[int] = []
        also_taken: list[int] = []
        try:
            holder = self._take(name, purpose, begin, begin + timeout_minutes * 60, timeout_minutes, exclusive, taken,
                                _number('LIBERAFX_MEASURE_DRAIN_MINUTES', 5) if drain_minutes is None else drain_minutes,
                                _number('LIBERAFX_MEASURE_RETRY_MINUTES', 2) if retry_minutes is None else retry_minutes,
                                int(_number('LIBERAFX_MEASURE_MAX_GIVEBACKS', 3)) if max_give_backs is None else max_give_backs, also, also_taken)
        except BaseException:   # timeout, Ctrl+C: leave nothing behind
            for lock, slots in ((name, taken), (also, also_taken)):
                if lock:
                    self._give_back(lock, slots)
                    self._leave_queue(lock)
            raise
        for lock, slots in ((name, taken), (also, also_taken)):
            if lock:
                self._depth[lock], self._slots[lock] = 1, slots
        if holder == self.pid:
            write_wait(name, purpose, _now() - begin)
            if name == 'measure':
                self._show_load('at the start')
        return holder

    @staticmethod
    def _pause(seconds: float) -> None:
        """Every wait of this class sleeps here."""
        wish = os.environ.get('LIBERAFX_LOCK_GIVE_UP')
        if wish and os.path.exists(wish):
            raise GivenUp('Nobody waits for this job any more: the lock is given up.')
        _sleep(seconds)

    def _take(self, name: str, purpose: str, begin: float, deadline: float, timeout_minutes: float, exclusive: bool, taken: list[int],
              drain_minutes: float, retry_minutes: float, max_give_backs: int, also: str, also_taken: list[int]) -> int:
        slots = slot_count(name)
        variable = owner_variable(name)
        first = name == COMPILE and os.environ.get(FIRST) == '1'
        # The compile slots above the usual ones are the CI's, whatever LIBERAFX_ENGINE_SLOTS says.
        common = min(slots, DEFAULT_SLOTS[COMPILE]) if name == COMPILE else slots
        if name == TESTS:
            self._give_starters_compile_back()
        started = processes.started_at(self.pid)
        asked = {
            'pid': self.pid, 'processStart': _iso(started) if started else '', 'purpose': purpose, 'user': _user_name(),
            'machine': socket.gethostname(), 'started': _iso(datetime.datetime.now().astimezone()), 'exclusive': exclusive, 'copy': str(paths.REPOSITORY),
            **({'first': True} if first else {}),
        }
        record = _written(asked)
        wait_path = lock_path(f'{name}.wait')
        give_backs = 0
        self._last_report = float('-inf')

        def wait(text: str, seconds: float = 5) -> None:
            if _now() > deadline:
                raise LockTimeout(f"Engine lock '{name}' not taken after {timeout_minutes:g} minutes: {text}")
            self._report(f"Waiting for engine lock '{name}': {text} ...")
            self._pause(seconds)

        while True:
            # Scripts from before the per-engine locks take one 'engine' lock for everything: wait for it too.
            legacy = read_lock(lock_path('engine')) if name in ENGINES else None
            if holder_alive(legacy) and not self._is_mine(legacy, 'LIBERAFX_ENGINE_LOCK_OWNER'):
                wait(f'the old machine-wide engine lock is held by {_describe(legacy)}')
                continue
            # A process started under a holder of this engine's lock shares it instead of waiting on its own parent.
            if not exclusive and not taken:
                for slot in range(1, slots + 1):
                    holder = read_lock(slot_path(name, slot))
                    if self._is_starters(holder, variable):
                        self.say(f"Engine lock '{name}' is held by parent process {holder['pid']}; running under it.")
                        return holder['pid']
                    if self._is_own(holder):   # taken through another EngineLocks of this process
                        taken.append(slot)
                        return self.pid
            if name not in self._tickets:
                self._tickets[name] = lock_queue.draw(wait_path.parent, name, slots if first else common, record)
            if also and (blocked := self._blocked(also, record)):
                # Nobody waits for one with the other in the hand: the slots go to the next in the queue, this job keeps its place.
                self._give_back(name, taken)
                if self._is_own(read_lock(wait_path)):
                    self._remove_file(wait_path)
                lock_queue.step_aside(self._tickets[name])
                wait(f"'{also}' is not free: {blocked[0]}", blocked[1])
                continue
            if also and (short := self._short_of_memory()):
                self._give_back(name, taken)
                lock_queue.step_aside(self._tickets[name])
                if first and _now() - self._short_since >= MEMORY_PATIENCE and _create(wait_path, record):
                    self.say(f"Memory: the Unreal build of the CI is the next in '{name}' now; no compile of an agent starts before it.")
                wait(short)
                continue
            before, all_waiting = lock_queue.look(self._tickets[name])
            soon = lock_queue.pause(len(before), all_waiting, slots)
            # Nobody takes an engine slot or a build lock while another process measures.
            if name != 'measure':
                measuring = self._other_measurement()
                # A step of a job that already holds a lock goes on: the measurement waits for that job to end anyway,
                # and holding the step back would leave both waiting on each other until the drain time runs out.
                if measuring and not self._in_running_job():
                    # An exclusive job gives back the slots it has so far: the measuring lock waits for every slot holder.
                    self._give_back(name, taken)
                    wait(f"process {measuring['pid']} is measuring ({measuring.get('purpose')}) and needs a quiet machine")
                    continue
            # An exclusive job queues in <engine>.wait.lock (one at a time); later jobs leave the freed slots to it
            # instead of overtaking it.
            queued = read_lock(wait_path)
            if queued and not holder_alive(queued):
                self._remove_stale(wait_path, queued)
                queued = None
            if name == COMPILE and first and not exclusive and queued and queued.get('first') and not queued.get('exclusive') and not self._is_own(queued):
                queued = None   # the CI's Unreal build waits for memory: that holds agents back, not the CI's other compiles
            # Who comes this far passes the older tickets when it has the queue file, or when a measurement (or a job with the old lock)
            # is there: that one holds the others back and waits for this process, so each would wait for the next for ever.
            passes = (self._is_own(queued) or holder_alive(legacy) or name != 'measure' and holder_alive(read_lock(lock_path('measure'))))
            first_slot = 1 if passes else max((min(ticket.slots, common) if first else ticket.slots for ticket in before), default=0) + 1
            if exclusive and not self._is_own(queued):
                if queued:
                    wait(f'another exclusive job, {_describe(queued)}, is queued')
                    continue
                if first_slot > 1:
                    wait(self._line(before), soon)
                    continue
                if not _create(wait_path, record):
                    time.sleep(0.05)
                    continue
                queued = None
                first_slot = 1
            # Test hook (Test-EngineLockSlots.py, race): a pause between the measuring check above and taking the slot,
            # the window in which a measuring job can take its lock and find no engine job.
            if name != 'measure' and os.environ.get('LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS'):
                _sleep(float(os.environ['LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS']))
            last_slot = common if slots > common and not first and ci_waits_to_compile() else slots
            crowded = name in NEEDS_GB and not exclusive and first_slot <= slots and not has_room(name)
            if crowded:
                last_slot = slots - 1
            busy = self._take_slots(name, range(first_slot, last_slot + 1), exclusive, queued, asked, taken, variable)
            done = len(taken) == slots if exclusive else bool(taken)
            # Check the measuring lock again now that the slot is ours. A measuring job writes its lock first and then
            # looks for engine slots; an engine job writes its slot first and then looks for the measuring lock. So at
            # least one of the two sees the other, and a measuring job that started in between never finds the machine
            # quiet while this job runs. The engine job is the one that steps back.
            # A step of a running job does not step back (the measurement waits for its job; see above).
            if done and name != 'measure' and self._other_measurement() and not self._in_running_job():
                self._give_back(name, taken)
                continue
            if done and also and self._take_slots(also, range(1, 2), False, None, asked, also_taken, ''):
                self._give_back(name, taken)   # somebody was faster
                continue
            if not done:
                if name == COMPILE and queued and busy == queued and not queued.get('exclusive'):
                    wait(f'{_describe(queued)}, waits for memory and is the next', soon)
                    continue
                wait(f"held by {_describe(busy)}, {since(busy)}" if busy else self._line(before) if before else 'too little memory is free' if crowded else 'every slot is busy', soon)
                continue
            self._short_since, self._memory_told = None, False   # the next build of this process looks anew
            for lock in filter(None, (name, also)):
                self._leave_queue(lock)
                self._variables[lock] = os.environ.get(owner_variable(lock))
                os.environ[owner_variable(lock)] = str(self.pid)
            which = f' (all {slots} slots)' if exclusive and slots > 1 else f' (slot {taken[0]} of {slots})' if slots > 1 else ''
            self.say(f"Engine lock '{name}' taken{which}{f' with {also!r}' if also else ''}: {purpose}")
            if name != 'measure' or self._drain(deadline, timeout_minutes, drain_minutes * 2 ** give_backs,
                                                give_backs >= max_give_backs):
                return self.pid
            # Still draining: give the lock back so the jobs queued behind it run, and try again later.
            self._give_back(name, taken)
            self._restore_variable(name)
            give_backs += 1
            pause = min(retry_minutes, 16)
            then = ('then keeps it until the machine is quiet' if give_backs >= max_give_backs
                    else f'then drains for up to {drain_minutes * 2 ** give_backs:g} min')
            self.say(f'Measuring lock: gave the lock back so queued jobs can run, trying again in {pause:g} min ({then}).')
            resume = _now() + pause * 60
            while _now() < resume:
                if _now() > deadline:
                    raise LockTimeout(f"The measuring lock waited {timeout_minutes:g} minutes for: {'; '.join(self._other_jobs())}.")
                self._pause(1)
            retry_minutes = min(retry_minutes * 2, 16)

    def _short_of_memory(self) -> str:
        """What an Unreal build waits for, or '' when it can start: there is memory, or it has waited as long as an engine run would."""
        longest = memory_watch.longest_wait()
        if longest <= 0:
            return ''
        wanted = _wanted_room(UNREAL_BUILD)
        if wanted is None:
            enough, words = memory_watch.room(UNREAL_BUILD_GB)
        else:
            free = processes.machine_memory().free_commit / 2 ** 30
            enough, words = free >= wanted, f'{free:.1f} GB of commit are free, it needs {wanted:g} GB ({UNREAL_BUILD}.room)'
        if self._short_since is None:
            if enough:
                return ''
            self._short_since = _now()
            self._last_report = float('-inf')
        waited = _now() - self._short_since
        if not enough and waited < longest:
            self._memory_told = False
            return f'the Unreal build waits for memory, {waited:.0f} s so far and at most {longest:.0f} s, and holds no slot: {words}'
        if not self._memory_told:
            self._memory_told = True
            write_wait('memory', UNREAL_BUILD, waited)
            self.say(f'Memory: {"enough" if enough else "still too little"} for the Unreal build after {waited:.0f} s ({words})'
                     + ('.' if enough else '; it starts all the same. If it fails now, look at the memory of the machine first.'))
        return ''

    def _blocked(self, name: str, record: bytes) -> tuple[str, float] | None:
        """Why a lock of one slot cannot be taken now, and when to look again. Only looks, and queues there. The CI is the next one,
        whoever waits longer: it writes the queue file, which holds older copies back too."""
        path, wait_path = lock_path(name), lock_path(f'{name}.wait')
        queued = read_lock(wait_path)
        if queued and not holder_alive(queued):
            self._remove_stale(wait_path, queued)
            queued = None
        if os.environ.get(FIRST) == '1':
            before, soon = [], 1.0
            if not queued and not _create(wait_path, record):
                return 'another job of the CI queues', soon
            if queued and not self._is_own(queued):
                return f'{_describe(queued)}, is the next', soon
        else:
            if name not in self._tickets:
                self._tickets[name] = lock_queue.draw(wait_path.parent, name, 1, record)
            before, all_waiting = lock_queue.look(self._tickets[name])
            soon = lock_queue.pause(len(before), all_waiting, 1)
            if queued:
                return f'{_describe(queued)}, is the next', soon
        holder = read_lock(path)
        if holder_alive(holder) and not self._is_own(holder):
            return f'held by {_describe(holder)}, {since(holder)}', soon
        # A measurement holds the older ones back, and may wait for the job that this process is a step of.
        if before and not holder_alive(read_lock(lock_path('measure'))):
            return self._line(before), soon
        return None

    @staticmethod
    def _line(before: list[lock_queue.Ticket]) -> str:
        return f'{len(before)} jobs came earlier, the next is {_describe(read_lock(before[0].path))}'

    def _take_slots(self, name: str, slots: range, exclusive: bool, queued: dict | None, asked: dict, taken: list[int],
                    variable: str) -> dict | None:
        """One try at every slot that is still missing (one is enough unless exclusive). Returns who is in the way."""
        if queued and not exclusive and not self._is_own(queued):
            return queued
        busy = None
        for slot in slots:
            path = slot_path(name, slot)
            while slot not in taken:
                if _create(path, _written({**asked, 'heldSince': _iso(datetime.datetime.now().astimezone())})):
                    taken.append(slot)
                    break
                holder = read_lock(path)
                # This process's own slot, or (for exclusive) the slot of the process that started this one.
                if self._is_own(holder) or exclusive and self._is_starters(holder, variable):
                    taken.append(slot)
                elif holder and not holder_alive(holder):
                    self.say(f"Engine lock '{name}': removing a stale lock of process {holder['pid']} ({holder.get('purpose')}).")
                    self._remove_stale(path, holder)
                    if path.exists() and read_lock(path) == holder:   # somebody is reading it: next time
                        busy = busy or holder
                        break
                else:
                    busy = busy or holder
                    break
            if taken and not exclusive:
                break
        return busy

    def _drain(self, deadline: float, timeout_minutes: float, limit_minutes: float, keep: bool) -> bool:
        """Quiet machine: waits for every engine and build job that started before the measuring lock to end. False when
        they did not within the drain time (never with keep)."""
        begin = _now()
        self._last_report = float('-inf')
        alone_since = None
        while True:
            others = self._other_jobs()
            if not others:
                found = quiet.strays(holder_ids() | {self.pid, os.getpid()})
                if not found:
                    break
                alone_since = _now() if alone_since is None else alone_since
                whom = '; '.join(map(str, found))
                # Nobody can be made to end them, so the lock is not held for long: every engine job waits behind it.
                if _now() - alone_since >= _number('LIBERAFX_MEASURE_STRAY_MINUTES', 5) * 60 or _now() > deadline:
                    self._restore_variable('measure')
                    raise NotQuiet(f'Not measured: the machine is not quiet. Outside every engine lock: {whom}. End it if it is yours; this tool never does.')
                self._report(f'Measuring lock: the machine is not quiet, outside every engine lock: {whom}; waiting for it to end ...')
                self._pause(5)
                continue
            whom = '; '.join(others)
            if _now() > deadline:
                self._restore_variable('measure')
                raise LockTimeout(f'The measuring lock waited {timeout_minutes:g} minutes for: {whom}.')
            if not keep and _now() - begin >= limit_minutes * 60:
                self.say(f'Measuring lock: still waiting for {whom} after {limit_minutes:g} min.')
                return False
            until = ' (keeping the lock until the machine is quiet)' if keep else ''
            self._report(f'Measuring lock: waiting for {whom} to end{until} ...')
            self._pause(5)
        self.say('Measuring lock: the machine is quiet.')
        return True

    def _show_load(self, when: str) -> None:
        load = quiet.load()
        self.say(f'The rest of the machine {when}: {load}')
        if load.high:
            self.say(f'WARNING: others use the machine {when} (above CPU {quiet.CPU_LIMIT:g} % or GPU {quiet.GPU_LIMIT:g} %); the numbers may be off.')

    def _check_end(self) -> None:
        """The command has ended and every engine job still waits, so each engine there now ran beside it, or was left by it."""
        holders = holder_ids() - {self.pid}
        self.disturbed = quiet.strays(holders)
        if self.disturbed:   # what the command started may be just about to end
            _sleep(3)
            self.disturbed = quiet.strays(holders)
        for stray in self.disturbed:
            self.say(f'NOT QUIET: outside every engine lock when the measurement ended: {stray}')
        self._show_load('at the end')

    def _report(self, text: str) -> None:
        if _now() - self._last_report >= 60:
            self.say(text)
            self._last_report = _now()

    def _restore_variable(self, name: str) -> None:
        before = self._variables.pop(name, None)
        if before is None:
            os.environ.pop(owner_variable(name), None)
        else:
            os.environ[owner_variable(name)] = before

    def exit(self, engine: str) -> None:
        """Releases the engine's lock when the outermost enter of this process ends."""
        name = resolve_name(engine)
        if not self._depth.get(name):
            return
        self._depth[name] -= 1
        if self._depth[name] == 0:
            self._release(name, self._slots.pop(name))

    def _release(self, name: str, slots: list[int]) -> None:
        own = [slot for slot in slots if self._is_own(read_lock(slot_path(name, slot)))]
        if own and name == 'measure':
            try:
                self._check_end()
            except Exception as error:   # the lock is given back whatever happens
                self.say(f'WARNING: whether the machine was quiet could not be checked: {error!r}')
        self._give_back(name, own.copy())
        if name in self._variables:
            self._restore_variable(name)
        if own:
            self.say(f"Engine lock '{name}' released.")

    @contextlib.contextmanager
    def held(self, engine: str, purpose: str, **options):
        self.enter(engine, purpose, **options)
        try:
            yield self
        finally:
            self.exit(engine)

    @contextlib.contextmanager
    def compiling(self, purpose: str, *, unreal: bool = False, **options):
        """For everything that only compiles. unreal: it starts Unreal's build tool."""
        if unreal and not self._has(COMPILE) and not self._has(UNREAL_BUILD):
            self.enter(COMPILE, purpose, also=UNREAL_BUILD, **options)
            try:
                yield self
            finally:
                self.exit(COMPILE)
                self.exit(UNREAL_BUILD)
        else:   # with a lock of its own or of the process that started it there is nothing to take together
            with self.held(COMPILE, purpose, **options), self.held(UNREAL_BUILD, purpose, **options) if unreal else contextlib.nullcontext():
                yield self

    def _has(self, name: str) -> bool:
        return bool(self._depth.get(name)) or any(self._is_mine(read_lock(slot_path(name, slot)), owner_variable(name)) for slot in range(1, slot_count(name) + 1))


def write_wait(name: str, purpose: str, seconds: float) -> None:
    target = os.environ.get('LIBERAFX_LOCK_WAIT_LOG')
    if not target:
        return
    line = json.dumps({'engine': name, 'purpose': purpose, 'waitSeconds': round(seconds, 1)}, separators=(',', ':')) + '\n'
    # Several processes may append at once: retry a sharing violation briefly.
    for _ in range(20):
        try:
            with open(target, 'ab') as log:
                log.write(line.encode())
            return
        except PermissionError:
            time.sleep(0.05)
        except OSError:
            return


def stop_waiters(roots: list[int]) -> list[int]:
    """Stops each given process tree that holds no engine lock (it is still waiting for one, or has not reached its engine
    work yet), so a run that has already failed does not leave children queued for hours (#238). A tree that holds an engine
    lock is left to finish. Returns the stopped roots."""
    holding = set()
    for path in lock_files():
        holder = None if path.name.endswith('.wait.lock') else read_lock(path)   # a queued exclusive job is still waiting
        if holder_alive(holder):
            holding.add(holder['pid'])
    stopped = []
    for root in roots:
        if processes.is_running(root) and not holding.intersection(processes.tree(root)):
            processes.stop_tree(root)
            stopped.append(root)
    return stopped
