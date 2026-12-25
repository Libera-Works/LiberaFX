"""Checks the counted engine slots and the measuring lock of Tools/liberatools/engine_lock.py (#269).

Each case uses its own private lock folder, so it never touches the machine's real engine locks, and cases run side by side.
A case starts small processes (holders) that take a lock, write a marker file once they hold it, and stay:
- slots: Unity has two slots: two holders run at once, a third waits until one ends. An exclusive job waits for every slot,
  and a job that arrives while it waits does not overtake it, even while a slot is free.
- measure: The measuring lock waits for a running engine job to end; while it is held, a new engine job waits; a child of the
  measuring process takes an engine slot at once; when the measuring lock is released, the waiting job runs.
- stale: A slot whose process is gone is removed and taken, whether its record was made up, its process id is in use again,
  or its holder was killed.
- drain: A measuring job still waiting after its drain time gives the lock back: the engine job queued behind it runs, and
  the measuring job takes the lock again once the machine is quiet.
- race: An engine job that checked the measuring lock just before a measuring job took it (a test pause holds it in that
  window) does not run while the measuring job measures; it runs once the measuring lock is released.
- keep: After its last give-back a measuring job keeps the lock until the machine is quiet: a job that arrives then waits,
  the measuring job measures once the running job ends.
- release: A release frees the slot even when another process is reading the lock file at that moment.
- order: Seven jobs wait and get the slot in the order in which they came, though each holder and one waiter are killed. Beside older
  copies, which know no tickets, everybody gets a turn and those with a ticket keep their order.
- tickets: A ticket of a process that is gone is removed; one of a process that looks no more is passed; one of a living waiter
  keeps the slots that it counts, and no others.
- compiling: A waiting engine run gets its slot while every compile slot is held; a third compile waits; a second Unreal build waits
  without a compile slot; the measuring lock waits for compiles and keeps new ones out, an Unreal build that waits too.
- together: An Unreal build that waits for a compile slot does not hold 'unreal-build', so that of the CI starts at once; one that
  waits for 'unreal-build' lets later compiles pass, and has its old place when it is free.
- first: The local CI has a compile slot that agents cannot take, and its Unreal build is the next one.
- extra: An agent that counts three compile slots leaves the third to a CI job that waits, also to one of an old copy without a ticket.
- step: A step of a job that already holds a build lock takes its engine slot while a measurement waits for that job.

Old checkouts still take the same locks with the PowerShell module this code replaced (#315). So every case runs
three times: all holders Python (new), and the holders alternately old and new, beginning with either (old-new,
new-old). The old module is read from git history. Without PowerShell, or without that history (a shallow clone), the mixed
runs are left out, and the test says so.

Nothing is decided by elapsed time, so a busy machine makes the test slower, not wrong. In a holder the module's clock and
sleep are replaced: every wait between two tries is counted and cut short, so "stays out" means the job was seen to try and
fail again; a holder can be held still between two tries; and drain times pass on a clock the test moves. The test moves a
clock only after the holder was seen to begin a wait: what it measures from (the start of a drain or of a retry pause) is
read before that wait, so a step cannot land first and be swallowed. --clock-delay makes every clock read of a holder wait
first, which forces the orders a busy machine gives by chance.
A failure prints the case's state: lock files, and per holder its markers, waits, clock and output. --timeout-seconds only
bounds how long a condition that never comes true is awaited."""
import argparse
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import traceback
from pathlib import Path

from liberatools import engine_lock, files, memory_watch, paths, processes

TOOLS = Path(__file__).resolve().parent
BUILD = 'build-0123456789abcdef'
MIXES = ('new', 'old-new', 'new-old')
OPTIONS = argparse.Namespace()


# --- A holder in Python: this file, started with --holder ---------------------------------------------------------
class Holder:
    """Files next to its marker: .pid, .polls (its length: waits so far), .hold / .held (stop between two tries),
    .paused / .go (the race pause), .clock (its length: minutes its clock is ahead)."""

    def __init__(self, spec: dict):
        self.spec = spec
        self.marker = Path(spec['marker'])

    def file(self, suffix: str) -> Path:
        return self.marker.with_name(self.marker.name + suffix)

    def moment(self, seconds: float = 0.2) -> None:
        time.sleep(seconds)
        if not processes.is_running(self.spec['test']):
            os._exit(9)   # no orphans

    def await_file(self, suffix: str) -> None:
        while not self.file(suffix).exists():
            self.moment()

    def now(self) -> float:
        time.sleep(self.spec['clockDelay'] / 1000)
        clock = self.file('.clock')
        return time.time() + 60 * (clock.stat().st_size if clock.exists() else 0)

    def sleep(self, seconds: float) -> None:
        if seconds == 777:
            self.file('.paused').touch()
            self.await_file('.go')
            return
        with open(self.file('.polls'), 'a') as polls:
            polls.write('.')
        self.moment()
        while self.file('.hold').exists():
            self.file('.held').touch()
            self.moment(0.05)

    def run(self) -> None:
        self.file('.pid').write_text(str(os.getpid()))
        engine_lock._now, engine_lock._sleep = self.now, self.sleep
        if self.spec['race']:
            os.environ['LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS'] = '777'
        locks = engine_lock.EngineLocks()
        if self.spec['lock'].startswith('compiling'):
            # Only the made-up waiters of this case, not the machine's.
            real = engine_lock.without_ticket
            engine_lock.without_ticket = lambda: [job for job in real() if str(self.marker.parent) in job[1]]
            if self.spec['lock'].endswith('-extra'):
                os.environ['LIBERAFX_ENGINE_SLOTS'] = 'compile=3'
            if self.spec['lock'].endswith('-first'):
                os.environ |= engine_lock.compiles_first()
            self.compiling = locks.compiling(self.spec['purpose'], unreal='-unreal' in self.spec['lock'])
            self.compiling.__enter__()   # until this process ends
        else:
            locks.enter(self.spec['lock'], self.spec['purpose'], **self.spec['options'])
        if self.spec['waitGo']:
            self.await_file('.go')
        if self.spec['child']:
            subprocess.Popen(self.spec['child'], **processes.hidden_window())
        if self.spec['releases']:
            self.file('.releasing').touch()
            locks.exit(self.spec['lock'])
        self.marker.touch()
        while True:
            self.moment(0.5)


# --- The same holder with the old module --------------------------------------------------------------------------
OLD_HOLDER = r'''
$ErrorActionPreference = 'Stop'
$spec = Get-Content -LiteralPath $args[0] -Raw | ConvertFrom-Json
$global:HolderFile = $spec.marker; $global:HolderTest = $spec.test; $global:HolderClockDelay = $spec.clockDelay
[IO.File]::WriteAllText("$HolderFile.pid", "$PID")
function global:Wait-Moment([int] $Milliseconds = 200) {
    [Threading.Thread]::Sleep($Milliseconds)
    if (-not (Get-Process -Id $HolderTest -ErrorAction SilentlyContinue)) { [Environment]::Exit(9) }
}
function global:Wait-File([string] $Suffix) { while (-not [IO.File]::Exists("$HolderFile$Suffix")) { Wait-Moment } }
function global:Get-Date {
    if ($HolderClockDelay) { [Threading.Thread]::Sleep($HolderClockDelay) }
    $clock = [IO.FileInfo]::new("$HolderFile.clock")
    [datetime]::Now.AddMinutes($(if ($clock.Exists) { $clock.Length } else { 0 }))
}
function global:Start-Sleep([double] $Seconds, [int] $Milliseconds) {
    if ($Seconds -eq 777) { [IO.File]::WriteAllText("$HolderFile.paused", ''); Wait-File '.go'; return }
    [IO.File]::AppendAllText("$HolderFile.polls", '.')
    Wait-Moment
    while ([IO.File]::Exists("$HolderFile.hold")) { [IO.File]::WriteAllText("$HolderFile.held", ''); Wait-Moment 50 }
}
Import-Module $spec.module
if ($spec.race) { $env:LIBERAFX_ENGINE_LOCK_TEST_RACE_SECONDS = 777 }
$options = @{ Engine = $spec.lock; Purpose = $spec.purpose }
foreach ($option in $spec.options.PSObject.Properties) { $options[$option.Name -replace '_'] = $option.Value }
Enter-EngineLock @options
if ($spec.waitGo) { Wait-File '.go' }
if ($spec.child) { Start-Process -FilePath $spec.child[0] -ArgumentList @($spec.child | Select-Object -Skip 1 | ForEach-Object { "`"$_`"" }) -WindowStyle Hidden }
if ($spec.releases) { [IO.File]::WriteAllText("$HolderFile.releasing", ''); Exit-EngineLock -Engine $spec.lock }
[IO.File]::WriteAllText($HolderFile, '')
while ($true) { Wait-Moment 500 }
'''

def old_module() -> str:
    """The PowerShell module as the last commit that had it; '' when it cannot be found."""
    def git(*arguments: str) -> str:
        return subprocess.run(['git', '-C', str(TOOLS.parent), *arguments], capture_output=True, encoding='utf-8').stdout
    name = 'Tools/EngineLock.psm1'
    removed = git('log', '-1', '--diff-filter=D', '--format=%H', '--', name).strip()
    return git('show', f'HEAD:{name}') or (git('show', f'{removed}^:{name}') if removed else '')


# --- The test's side ------------------------------------------------------------------------------------------------
class Failed(Exception):
    pass


class Case:
    """One case: its lock folder, its holders, and what it found wrong."""

    def __init__(self, name: str, mix: str, folder: Path, module: Path):
        self.name, self.mix, self.folder, self.module = name, mix, folder, module
        self.label = name if mix == 'new' else f'{name}, {mix}'
        self.markers = folder / 'markers'
        self.markers.mkdir(parents=True)
        self.room(-1_000_000, 'unreal-build')
        self.room(1_000_000)   # no case depends on the memory of this machine
        self.failures: list[str] = []
        self.running: dict[str, subprocess.Popen] = {}
        self.made = 0

    def room(self, gigabytes: int, lock: str = 'tests') -> None:
        # -1_000_000 is always enough: a running Unreal build takes its own need off the free memory of this machine, which can leave less than 0.
        (self.folder / f'{lock}.room').write_text(str(gigabytes))

    # --- Holders -----------------------------------------------------------------------------------------
    def command(self, name: str, lock: str, kind: str = '', child: list[str] | None = None, wait_go: bool = False,
                releases: bool = False, race: bool = False, **options) -> list[str]:
        """Writes down what the holder does (no command-line quoting) and returns how to start it."""
        if not kind:
            kind = 'new' if self.mix == 'new' else self.mix.split('-')[self.made % 2]
            self.made += 1
        spec = self.markers / f'{name}.json'
        spec.write_text(json.dumps({
            'marker': str(self.markers / name), 'lock': lock, 'purpose': f'test {name} ({kind})', 'kind': kind, 'options': options,
            'child': child or [], 'waitGo': wait_go, 'releases': releases, 'race': race, 'test': os.getpid(), 'clockDelay': OPTIONS.clock_delay,
            'module': str(self.module)}), encoding='utf-8')
        if kind == 'new':
            return [sys.executable, str(Path(__file__).resolve()), '--holder', str(spec)]
        script = self.markers / f'{kind}.ps1'
        if not script.exists():
            script.write_text(OLD_HOLDER, encoding='utf-8')
        return ['pwsh', '-NoProfile', '-File', str(script), str(spec)]

    def start(self, name: str, lock: str, **what) -> None:
        command = self.command(name, lock, **what)
        environment = {key: value for key, value in os.environ.items()   # the machine's own settings must not reach the test
                       if not key.upper().startswith(('LIBERAFX_ENGINE_LOCK_', 'LIBERAFX_MEASURE_', 'LIBERAFX_LOCK_WAIT_LOG', memory_watch.LONGEST_WAIT, engine_lock.FIRST))}
        environment |= {'LIBERAFX_LOCK_DIR': str(self.folder), 'LIBERAFX_ENGINE_SLOTS': 'unity=2,unreal=1,godot=1',
                        'LIBERAFX_MEASURE_PROGRAMS': 'none', 'LIBERAFX_MEASURE_SAMPLE_SECONDS': '0.1'}
        with open(self.markers / f'{name}.out', 'wb') as out, open(self.markers / f'{name}.err', 'wb') as err:
            self.running[name] = subprocess.Popen(command, stdout=out, stderr=err, env=environment, **processes.hidden_window())

    def pid(self, name: str) -> int:
        try:
            return int((self.markers / f'{name}.pid').read_text())
        except (OSError, ValueError):
            return 0

    def stop(self, name: str) -> None:
        """The process is gone (so its lock is stale) when this returns."""
        process = self.running.pop(name, None)
        if process:
            process.kill()
        since = processes.start_time(self.pid(name))
        if since and since <= (self.markers / f'{name}.pid').stat().st_mtime:   # else it has ended, and the id is somebody else's
            processes.stop(self.pid(name), since)
        if process:
            process.wait()
        if not processes.wait_gone(self.pid(name), OPTIONS.timeout_seconds):
            raise Failed(f'{name} could not be stopped.')

    # --- Looking -----------------------------------------------------------------------------------------
    def flag(self, name: str) -> None:
        (self.markers / name).touch()

    def has(self, name: str) -> bool:
        return (self.markers / name).exists()

    def length(self, name: str) -> int:
        file = self.markers / name
        return file.stat().st_size if file.exists() else 0

    def output(self, name: str, stream: str) -> str:
        file = self.markers / f'{name}.{stream}'
        return file.read_text(encoding='utf-8', errors='replace') if file.exists() else ''

    def lock_file(self, lock: str) -> Path:
        return self.folder / f'{lock}.lock'

    def is_locked_by(self, lock: str, name: str) -> bool:
        holder = engine_lock.read_lock(self.lock_file(lock))
        return bool(holder) and holder['pid'] == self.pid(name)

    def wait_for(self, condition, what: str) -> None:
        deadline = time.monotonic() + OPTIONS.timeout_seconds
        while not condition():
            for name, process in self.running.items():
                if process.poll() is not None:
                    raise Failed(f"The holder {name} ended while waiting for {what}. {self.output(name, 'err')}")
            if time.monotonic() > deadline:
                raise Failed(f'Timed out after {OPTIONS.timeout_seconds} s waiting for {what}.')
            time.sleep(0.1)

    def tickets(self, lock: str) -> dict[int, Path]:
        """Process id and file of every ticket."""
        return {int(path.name.split('.')[3]): path for path in self.folder.glob(f'{lock}.*.ticket')}

    def wait_ticket(self, lock: str, name: str) -> None:
        self.wait_for(lambda: self.pid(name) in self.tickets(lock), f'{name} to draw its ticket')

    def wait_holds(self, name: str, what: str) -> None:
        self.wait_for(lambda: self.has(name), what)

    def wait_lock(self, lock: str, name: str, what: str) -> None:
        self.wait_for(lambda: self.is_locked_by(lock, name), what)

    def stays(self, name: str, why: str) -> None:
        """Two whole tries that began after this call and did not get the lock: the first wait counted may end a try that
        began before it. A holder that gets the lock writes its marker instead and waits no more."""
        until = self.length(f'{name}.polls') + 3
        self.wait_for(lambda: self.has(name) or self.length(f'{name}.polls') >= until, f'{name} to try for its lock again')
        if self.has(name):
            self.failures.append(f'[{self.label}] {why}')

    def suspend(self, name: str) -> None:
        """Holds a waiting holder still between two tries, so the test can change the locks before its next one."""
        self.flag(f'{name}.hold')
        self.wait_holds(f'{name}.held', f'{name} to stop between two tries')

    def resume(self, name: str) -> None:
        (self.markers / f'{name}.hold').unlink()

    def step_clock(self, name: str, minutes: int) -> None:
        """Moves a holder's clock, once it has begun a wait after this call: the time it measures from (the start of its drain
        or of its retry pause) is read before that wait. Moved earlier, the step could be part of that time already, and the
        pause would then end on a clock nobody moves again."""
        seen = self.length(f'{name}.polls')
        self.wait_for(lambda: self.length(f'{name}.polls') > seen, f'{name} to wait, so that its clock can be moved')
        with open(self.markers / f'{name}.clock', 'a') as clock:
            clock.write('.' * minutes)

    def state(self) -> str:
        """What a failed case leaves behind, for the log: the next failure has to explain itself."""
        lines = [f"state of [{self.label}] at {time.strftime('%H:%M:%S')}:"]
        for file in sorted(self.folder.glob('*.lock')):
            try:
                lines.append(f"    {file.name}: {file.read_text(encoding='utf-8', errors='replace')}")
            except OSError as error:
                lines.append(f'    {file.name}: unreadable, {error}')
        for spec in sorted(self.markers.glob('*.json')):
            name = spec.stem
            flags = ' '.join(flag for flag in ('hold', 'held', 'paused', 'go', 'releasing') if self.has(f'{name}.{flag}'))
            lines.append(f"    {name} ({json.loads(spec.read_text(encoding='utf-8'))['kind']}): process {self.pid(name)} "
                         f"{'running' if processes.is_running(self.pid(name)) else 'ended'}, holds {self.has(name)}, "
                         f"waits {self.length(f'{name}.polls')}, clock +{self.length(f'{name}.clock')} min, flags: {flags}")
            lines += [f'      {stream}| {line}' for stream in ('out', 'err') for line in self.output(name, stream).splitlines()[-6:]]
        return '\n'.join(lines)

    def run(self) -> list[str]:
        try:
            CASES[self.name](self)
        except Failed as error:
            self.failures.append(f'[{self.label}] {error}')
        except Exception as error:
            self.failures.append(f'[{self.label}] {type(error).__name__}: {error}\n{traceback.format_exc()}')
        if self.failures:
            self.failures.append(self.state())
        for spec in self.markers.glob('*.json'):   # children too
            self.stop(spec.stem)
        return self.failures


# --- The cases --------------------------------------------------------------------------------------------------------
def slots(case: Case) -> None:
    # Two Unity slots run side by side; a third job waits for one of them.
    case.start('unityA', 'unity')
    case.start('unityB', 'unity')
    case.wait_for(lambda: case.has('unityA') and case.has('unityB'), 'two Unity jobs to hold the two slots')
    case.start('unityC', 'unity')
    case.stays('unityC', 'A third Unity job ran while both slots were held.')
    case.stop('unityA')
    case.wait_holds('unityC', 'the third Unity job to take the freed slot')

    # An exclusive job waits for every slot and a later job does not overtake it, even while a slot is free.
    case.start('unityExclusive', 'unity', exclusive=True)
    case.wait_lock('unity.wait', 'unityExclusive', 'the exclusive Unity job to queue')
    case.suspend('unityExclusive')
    case.stop('unityB')
    case.start('unityD', 'unity')
    case.stays('unityD', 'A later Unity job overtook the waiting exclusive job.')
    case.resume('unityExclusive')
    case.stays('unityExclusive', 'The exclusive Unity job ran while another job still held a slot.')
    case.stop('unityC')
    case.wait_holds('unityExclusive', 'the exclusive Unity job to hold every slot')
    case.stays('unityD', 'A Unity job ran while the exclusive job held every slot.')
    case.stop('unityExclusive')
    case.wait_holds('unityD', 'the later Unity job after the exclusive one')


def measure(case: Case) -> None:
    # The measuring lock waits for a running engine job, keeps new ones out, and lets its own children in.
    case.start('godotRun', 'godot')
    case.wait_holds('godotRun', 'a Godot job to hold its slot')
    case.start('measure', 'measure', drain_minutes=60, child=case.command('measureChild', 'unreal'))
    case.wait_lock('measure', 'measure', 'the measuring job to take its lock and drain')
    case.stays('measure', 'The measuring lock was taken while a Godot job was running.')
    case.start('unrealDuring', 'unreal')
    case.stays('unrealDuring', 'A new Unreal job started while a measuring job waited for the running one.')
    case.stop('godotRun')
    case.wait_holds('measure', 'the measuring lock once the Godot job ended')
    case.wait_holds('measureChild', "the measuring process's own child to take an Unreal slot")
    # The child's slot alone would keep this job out: end the child first.
    case.stop('measureChild')
    case.stays('unrealDuring', 'An Unreal job started while the machine was being measured.')
    case.stop('measure')
    case.wait_holds('unrealDuring', 'the waiting Unreal job after the measuring lock was released')


def stale(case: Case) -> None:
    # A slot whose process is gone is stale: it is removed and taken.
    case.lock_file('godot').write_text('{"pid":999999,"purpose":"gone","started":"2026-01-01T00:00:00Z"}')
    case.start('godotStale', 'godot')
    case.wait_holds('godotStale', 'a Godot job to replace a stale slot')
    # A process id in use again: the process that has it now is not the one that took the lock.
    case.lock_file('unreal').write_text(json.dumps({'pid': os.getpid(), 'processStart': '2026-01-01T00:00:00.0000000Z', 'purpose': 'reused id'}))
    case.start('unrealReused', 'unreal')
    case.wait_holds('unrealReused', 'an Unreal job to replace the slot of a reused process id')
    case.stop('godotStale')
    case.start('godotKilled', 'godot')
    case.wait_holds('godotKilled', 'a Godot job to replace the slot of a killed holder')


def release(case: Case) -> None:
    # A waiter may be reading the lock file when its owner releases it, which blocks the delete on Windows: the release must
    # not give up silently while the owner lives on. (If this machine is so slow that the delete starts after the reader
    # closed, the check passes without having tested it; it cannot fail wrongly.)
    case.start('godotDone', 'godot', wait_go=True, releases=True)
    case.wait_lock('godot', 'godotDone', 'a Godot job to hold its slot')
    with open(case.lock_file('godot'), 'rb'):
        case.flag('godotDone.go')
        case.wait_holds('godotDone.releasing', 'the Godot job to release its slot')
        time.sleep(0.5)
    case.wait_holds('godotDone', 'the release to return')
    if case.lock_file('godot').exists():
        case.failures.append(f'[{case.label}] A slot stayed held after its release, because another process was reading the lock file.')


def drain(case: Case) -> None:
    # A measuring job that is still draining after its drain time gives the lock back, so a job queued behind it runs, then
    # tries again after its retry pause and measures once all have ended.
    case.start('godotLong', 'godot')
    case.wait_holds('godotLong', 'a long Godot job to hold its slot')
    case.start('measureDrain', 'measure', drain_minutes=30, retry_minutes=30)
    case.wait_lock('measure', 'measureDrain', 'the measuring job to take its lock and drain')
    case.start('unrealQueued', 'unreal')
    case.stays('unrealQueued', 'An Unreal job ran before the draining measuring job gave the lock back.')
    case.step_clock('measureDrain', 31)
    case.wait_holds('unrealQueued', 'the Unreal job queued behind a draining measuring job')
    case.step_clock('measureDrain', 31)
    case.wait_lock('measure', 'measureDrain', 'the measuring job to take its lock again after its pause')
    case.stays('measureDrain', 'The measuring job measured while engine jobs were still running.')
    case.stop('unrealQueued')
    case.stop('godotLong')
    case.wait_holds('measureDrain', 'the measuring job to measure once the machine is quiet')


def race(case: Case) -> None:
    # An engine job checks the measuring lock (free) and pauses before taking its slot; meanwhile a measuring job takes its
    # lock and finds no engine slot. The engine job must step back, not run beside it.
    case.start('unrealRace', 'unreal', race=True)
    case.wait_holds('unrealRace.paused', 'the engine job to pause after its check of the measuring lock')
    case.start('measureRace', 'measure')
    case.wait_holds('measureRace', 'the measuring job to take its lock while the engine job pauses')
    case.flag('unrealRace.go')
    case.stays('unrealRace', 'An engine job that passed the measuring check just before the measuring lock was taken ran while the machine was measured.')
    case.stop('measureRace')
    case.wait_holds('unrealRace', 'the paused engine job after the measuring lock was released')


def keep(case: Case) -> None:
    # After its last give-back (one here) the measuring job keeps the lock until the machine is quiet: an engine job that
    # arrives after it took the lock again waits, even though the (doubled) drain time has long passed.
    case.start('godotLonger', 'godot')
    case.wait_holds('godotLonger', 'a long Godot job to hold its slot')
    case.start('measureHold', 'measure', drain_minutes=30, retry_minutes=30, max_give_backs=1)
    case.wait_lock('measure', 'measureHold', 'the measuring job to take its lock and drain')
    case.stays('measureHold', 'The measuring job measured while a Godot job was still running.')
    case.step_clock('measureHold', 31)
    case.wait_for(lambda: not case.lock_file('measure').exists(), 'the measuring job to give its lock back once')
    case.step_clock('measureHold', 31)
    case.wait_lock('measure', 'measureHold', 'the measuring job to take its lock again')
    case.step_clock('measureHold', 100)
    case.start('unrealLate', 'unreal')
    case.stays('measureHold', 'The measuring job measured while a Godot job was still running.')
    case.stays('unrealLate', 'An Unreal job ran while the measuring job kept the lock after its last give-back.')
    if not case.is_locked_by('measure', 'measureHold'):
        case.failures.append(f'[{case.label}] The measuring job gave its lock back more often than max_give_backs.')
    case.stop('godotLonger')
    case.wait_holds('measureHold', 'the measuring job to measure once the Godot job ended')
    case.stays('unrealLate', 'An Unreal job started while the machine was being measured.')
    case.stop('measureHold')
    case.wait_holds('unrealLate', 'the waiting Unreal job after the measurement')


def step(case: Case) -> None:
    # A step of a job that already holds a build lock (Select-Tests starting an engine run) takes its engine slot while a
    # measuring job waits for that job: otherwise each would wait for the other until the drain time.
    case.start('buildJob', BUILD, wait_go=True, child=case.command('buildStep', 'godot'))
    case.wait_lock(BUILD, 'buildJob', 'a job to hold its build lock')
    case.start('measureWaits', 'measure', drain_minutes=60)
    case.wait_lock('measure', 'measureWaits', 'the measuring job to take its lock and drain')
    case.stays('measureWaits', 'The measuring job measured while a job held a build lock.')
    # It came earlier than the step and waits for the measurement, which waits for the step: the step must not wait for it.
    case.start('godotEarlier', 'godot', kind='new')
    case.wait_ticket('godot', 'godotEarlier')
    case.stays('godotEarlier', 'A new Godot job started while a measuring job waited for the running ones.')
    case.flag('buildJob.go')
    case.wait_holds('buildStep', "the running job's own engine step during the measurement's drain")
    case.stays('measureWaits', 'The measuring job measured while a job and its engine step were running.')
    case.stop('buildStep')
    case.stop('buildJob')
    case.wait_holds('measureWaits', 'the measuring job once the job and its step ended')
    case.stop('godotEarlier')
    case.start('godotFresh', 'godot')
    case.stays('godotFresh', 'A new Godot job (not a step of a running job) started while the machine was being measured.')
    case.stop('measureWaits')
    case.wait_holds('godotFresh', 'the new Godot job after the measurement')


def compiling(case: Case) -> None:
    # The old module knows no compile slots, so the compiles are new in every mix; the engine runs and the measuring job are not.
    case.start('godotBefore', 'godot')
    case.wait_holds('godotBefore', 'a Godot run to hold its slot')
    case.start('godotWaits', 'godot')
    case.stays('godotWaits', 'A second Godot run did not wait for the first.')
    case.start('compileA', 'compiling', kind='new')
    case.start('unrealA', 'compiling-unreal', kind='new')
    case.wait_for(lambda: case.has('compileA') and case.has('unrealA'), 'a Godot compile and an Unreal build to run beside a Godot run')
    case.start('compileC', 'compiling', kind='new')
    case.stays('compileC', 'A third compile ran while both slots were held.')
    case.stop('godotBefore')
    case.wait_holds('godotWaits', 'the waiting Godot run while every compile slot is held')
    # The second Unreal build waits for the first and leaves the free slot to others.
    case.start('unrealB', 'compiling-unreal', kind='new')
    case.stays('unrealB', 'Two Unreal builds ran at once.')
    case.stop('compileA')
    case.wait_holds('compileC', 'the third compile, as the waiting Unreal build holds no compile slot')
    # unrealB is the next Unreal build and waits for a compile slot when the measurement begins. It holds nothing.
    case.start('compileD', 'compiling', kind='new')
    case.stays('compileD', 'A third compile ran while both slots were held.')
    case.suspend('unrealB')
    case.stop('unrealA')
    case.wait_holds('compileD', 'the next compile to take the slot of the Unreal build that ended')
    case.resume('unrealB')
    case.stays('unrealB', 'An Unreal build ran while both compile slots were held.')
    if case.is_locked_by('unreal-build', 'unrealB'):
        case.failures.append(f"[{case.label}] An Unreal build holds 'unreal-build' while it waits for a compile slot.")
    case.stop('godotWaits')
    case.start('measure', 'measure', drain_minutes=60)
    case.wait_lock('measure', 'measure', 'the measuring job to take its lock and drain')
    case.stays('measure', 'The measuring job measured while others compiled.')
    case.start('compileNew', 'compiling', kind='new')
    case.stays('compileNew', 'A new compile started while a measuring job waited for the running ones.')
    case.stop('compileC')
    case.stays('unrealB', 'A waiting Unreal build started while a measuring job waited for the running compiles.')
    case.stays('measure', 'The measuring job measured while others compiled.')
    case.stop('compileD')
    case.wait_holds('measure', 'the measuring job once every compile has ended')
    case.stays('compileNew', 'A compile started while the machine was being measured.')
    case.stop('measure')
    case.wait_for(lambda: case.has('compileNew') and case.has('unrealB'), 'the waiting compile and Unreal build after the measurement')


def together(case: Case) -> None:
    def holds_nothing(name: str) -> None:
        for lock in ('unreal-build', 'compile', 'compile.slot2', 'compile.slot3'):
            if case.is_locked_by(lock, name):
                case.failures.append(f'[{case.label}] {name} waits with {lock} in its hand.')
    for name in ('compileA', 'compileB'):
        case.start(name, 'compiling', kind='new')
        case.wait_holds(name, 'the first two compiles')
    case.start('unreal1', 'compiling-unreal', kind='new')
    case.stays('unreal1', 'An Unreal build ran while both compile slots were held.')
    holds_nothing('unreal1')
    # 2026-12-23: the landing waited 15 minutes for an Unreal build that waited itself.
    case.start('ciUnreal', 'compiling-unreal-first', kind='new')
    case.wait_holds('ciUnreal', 'the Unreal build of the CI while one of an agent waits for a compile slot')
    case.start('unreal2', 'compiling-unreal', kind='new')
    case.stays('unreal2', 'Two Unreal builds ran at once.')
    case.start('compileC', 'compiling', kind='new')
    case.stays('compileC', 'A third compile of an agent ran.')
    case.stop('compileA')
    case.wait_holds('compileC', 'the compile behind two Unreal builds that cannot start')
    case.stays('unreal1', 'Two Unreal builds ran at once.')
    holds_nothing('unreal1')
    # Now the Unreal builds could start, but for the compile slots: the first has its old place again, before a later compile.
    case.stop('ciUnreal')
    case.start('compileD', 'compiling', kind='new')
    case.wait_ticket('compile', 'compileD')
    case.stays('unreal1', 'An agent took the compile slot of the CI.')
    case.stop('compileB')
    case.wait_for(lambda: case.has('unreal1') or case.has('compileD'), 'the next job to take the free slot')
    case.stays('compileD', 'A later compile passed an Unreal build that could start.')
    case.stays('unreal2', 'Two Unreal builds ran at once.')
    holds_nothing('unreal2')
    case.stop('compileC')
    case.wait_holds('compileD', 'the compile behind the second Unreal build')
    case.stop('unreal1')
    case.wait_holds('unreal2', 'the second Unreal build after the first')
    if left := [*case.tickets('compile').values(), *case.tickets('unreal-build').values()]:
        case.failures.append(f'[{case.label}] Tickets were left: {left}')


def first(case: Case) -> None:
    # The local CI compiles while agents hold every slot, and is the next in the queue of the Unreal builds.
    case.start('agentUnreal', 'compiling-unreal', kind='new')
    case.wait_holds('agentUnreal', 'an Unreal build of an agent')
    case.start('agentGodot', 'compiling', kind='new')
    case.wait_holds('agentGodot', 'a compile of an agent')
    case.start('agentNext', 'compiling-unreal', kind='new')
    case.stays('agentNext', 'Two Unreal builds ran at once.')
    case.start('agentLast', 'compiling', kind='new')
    case.stays('agentLast', 'A third compile of an agent ran.')
    case.start('ci', 'compiling-first', kind='new')
    case.wait_holds('ci', 'a compile of the CI while agents hold both slots')
    case.stays('agentLast', 'An agent took the slot of the CI.')
    case.stop('ci')
    case.stays('agentLast', 'An agent took the slot of the CI.')
    case.start('ciUnreal', 'compiling-unreal-first', kind='new')
    case.wait_lock('unreal-build.wait', 'ciUnreal', 'the Unreal build of the CI to queue')
    case.stop('agentUnreal')
    case.wait_holds('ciUnreal', 'the Unreal build of the CI, before the agent that waited longer')
    case.stays('agentNext', 'An agent built beside the CI.')
    case.stop('ciUnreal')
    case.stop('agentGodot')
    case.wait_holds('agentNext', 'the waiting Unreal build after that of the CI')


def extra(case: Case) -> None:
    # 2026-12-23: agents were allowed a third slot for short jobs, and passed the CI's build again and again.
    for name in ('agent1', 'agent2'):
        case.start(name, 'compiling', kind='new')
        case.wait_holds(name, 'the first two compiles')
    case.start('extra1', 'compiling-extra', kind='new')
    case.wait_holds('extra1', 'a third compile while the CI does not wait')
    # The CI of a checkout from before the tickets: only its command line tells of it.
    waiter, runner = case.markers / 'Invoke-WithEngineLock.py', case.markers / 'LocalCi.py'
    waiter.write_text('import time; time.sleep(3600)', encoding='utf-8')
    runner.write_text(f'import subprocess, sys; subprocess.run([sys.executable, {str(waiter)!r}, "--engine", "compile", "--", "cmake"])', encoding='utf-8')
    old_ci = subprocess.Popen([sys.executable, str(runner), 'run'], **processes.hidden_window())
    try:
        case.wait_for(lambda: len(processes.tree(old_ci.pid)) > 1, 'the CI job of an old copy')
        case.start('extra2', 'compiling-extra', kind='new')
        case.stays('extra2', 'A fourth compile ran.')
        case.stop('extra1')
        case.stays('extra2', 'An agent took the third slot while a CI job of an old copy waited.')
    finally:
        processes.stop_tree(old_ci.pid)
        old_ci.wait()
    case.wait_holds('extra2', 'the third slot for an agent when the CI waits no more')
    case.start('extra3', 'compiling-extra', kind='new')
    case.stays('extra3', 'A fourth compile ran.')
    case.start('ci', 'compiling-first', kind='new')
    case.stays('ci', 'The CI compiled in a slot that is taken.')
    # The CI is between two tries when the slot gets free: only its ticket tells of it.
    case.suspend('ci')
    case.stop('extra2')
    case.stays('extra3', 'An agent took the third slot while a CI job with a ticket waited.')
    # A ticket of an older copy that counts the CI's slot as its own does not hold the CI up.
    test = os.getpid()
    greedy = case.folder / f'compile.1.s3.{test}.{round(processes.start_time(test) * 1000)}.ticket'
    greedy.touch()
    os.utime(greedy, (time.time() + 3600,) * 2)
    case.resume('ci')
    case.wait_holds('ci', 'the CI before the agents that waited longer for the third slot')
    greedy.unlink()
    case.stays('extra3', 'An agent took a slot beside the CI.')
    case.stop('ci')
    case.wait_holds('extra3', 'the third slot after the CI')


def memory(case: Case) -> None:
    # An Unreal build waits for memory with nothing in its hand; that of the CI is the next one after some minutes.
    case.room(1_000_000, 'unreal-build')
    for name in ('agentA', 'agentB'):
        case.start(name, 'compiling', kind='new')
        case.wait_holds(name, 'two compiles')
    case.start('ciUnreal', 'compiling-unreal-first', kind='new')
    case.stays('ciUnreal', 'The Unreal build started without memory for it.')
    if any(case.is_locked_by(lock, 'ciUnreal') for lock in ('compile.slot3', 'unreal-build', 'compile.wait')):
        case.failures.append(f'[{case.label}] The Unreal build of the CI holds something while it waits for memory.')
    case.start('agentC', 'compiling', kind='new')
    case.stays('agentC', 'A third compile ran.')
    case.stop('agentA')
    case.wait_holds('agentC', 'a compile of an agent in the first minutes')
    case.step_clock('ciUnreal', 6)
    case.wait_lock('compile.wait', 'ciUnreal', 'the Unreal build of the CI to become the next one')
    case.start('agentD', 'compiling', kind='new')
    case.stop('agentB')
    case.stays('agentD', 'An agent started to compile before the CI, which has waited for memory for minutes.')
    case.start('ciGodot', 'compiling-first', kind='new')
    case.wait_holds('ciGodot', 'another compile of the CI')
    case.stop('ciGodot')
    case.stays('ciUnreal', 'The Unreal build started without memory for it.')
    case.room(-1_000_000, 'unreal-build')
    case.wait_holds('ciUnreal', 'the Unreal build of the CI with memory')
    case.stays('agentD', 'Three compiles, one of them in the slot of the CI.')
    # An agent's build waits too, but holds nobody back. After the longest wait it starts all the same.
    case.room(1_000_000, 'unreal-build')
    case.stop('ciUnreal')
    case.wait_holds('agentD', 'the compile of the agent that let the CI pass')
    case.start('agentUnreal', 'compiling-unreal', kind='new')
    case.stop('agentC')
    case.stays('agentUnreal', 'The Unreal build of an agent started without memory for it.')
    case.step_clock('agentUnreal', 6)
    case.start('agentE', 'compiling', kind='new')
    case.wait_holds('agentE', 'a compile while the Unreal build of an agent waits for memory')
    case.stays('agentUnreal', 'The Unreal build of an agent started without memory for it.')
    case.stop('agentD')
    case.step_clock('agentUnreal', 15)
    case.wait_holds('agentUnreal', 'the Unreal build after the longest wait')


def checking(case: Case) -> None:
    # Does it compile? Such a build runs beside the compiles, a second one while there is memory, and nobody waits for them.
    case.room(1_000_000, 'check')
    for name in ('agentA', 'agentB'):
        case.start(name, 'compiling', kind='new')
        case.wait_holds(name, 'two compiles')
    case.start('check0', 'check', kind='new')
    case.wait_holds('check0', 'the first check beside two compiles')
    for name in ('check1', 'check2'):
        case.start(name, 'check', kind='new')
        case.wait_ticket('check', name)
    case.stays('check1', 'A second check ran without memory for it.')
    case.suspend('check1')
    case.room(-1_000_000, 'check')
    case.stays('check2', 'A check started out of turn.')
    case.resume('check1')
    case.wait_holds('check1', 'the second check with memory for it')
    case.stays('check2', 'Three checks at once.')
    case.start('ci', 'compiling-unreal-first', kind='new')
    case.wait_holds('ci', 'the CI beside a check')
    case.stop('check1')
    case.wait_holds('check2', 'the third check')
    case.stop('check0')
    case.start('measure', 'measure', drain_minutes=60)
    case.wait_lock('measure', 'measure', 'the measuring job to take its lock and drain')
    for name in ('agentA', 'agentB', 'ci'):
        case.stop(name)
    case.stays('measure', 'The machine was measured during a check.')
    case.start('check3', 'check', kind='new')
    case.stop('check2')
    case.wait_holds('measure', 'the measurement after the check')
    case.stays('check3', 'A check started during a measurement.')


def testing(case: Case) -> None:
    # Two jobs have built and go on with their tests: others compile, and the second one's tests wait for memory in the order of the tickets.
    for name in ('job1', 'job2'):
        case.start(name, 'compiling', kind='new', child=case.command(f'{name}Tests', 'tests', kind='new'), wait_go=True)
        case.wait_lock('compile' if name == 'job1' else 'compile.slot2', name, 'two compiles')
    case.start('next1', 'compiling', kind='new')
    case.stays('next1', 'A third compile ran.')
    case.flag('job1.go')
    case.wait_holds('job1Tests', 'the tests of the first job')
    case.wait_holds('next1', 'the next compile while the tests run')
    case.start('next2', 'compiling', kind='new')
    case.stays('next2', 'A third compile ran.')
    case.flag('job2.go')
    case.wait_ticket('tests', 'job2Tests')
    case.wait_holds('next2', 'the next compile while the tests of the second job only wait')
    case.stays('job2Tests', 'Two test runs without memory for the second.')
    case.start('later', 'tests', kind='new')
    case.wait_ticket('tests', 'later')
    case.suspend('job2Tests')
    case.room(-1_000_000)
    case.stays('later', 'A test run started out of turn.')
    case.resume('job2Tests')
    case.wait_holds('job2Tests', 'the second test run with memory for it')
    case.stays('later', 'Three test runs at once.')
    # A measurement waits for the tests, and new ones wait for it.
    case.start('measure', 'measure', drain_minutes=60)
    case.wait_lock('measure', 'measure', 'the measuring job to take its lock and drain')
    for name in ('next1', 'next2', 'job1', 'job2', 'job1Tests'):
        case.stays('measure', 'The machine was measured while tests ran.')
        case.stop(name)
    case.stays('later', 'Tests started while a measurement waited.')
    case.stop('job2Tests')
    case.wait_holds('measure', 'the measurement after the tests')
    case.stop('measure')
    case.wait_holds('later', 'the last tests')


def order(case: Case) -> None:
    # Who waits longest is next. The waiters are new in every mix; in the mixed ones two older copies, which know no tickets, wait too.
    case.start('running', 'godot')
    case.wait_holds('running', 'a Godot job to hold its slot')
    waiters = [f'waiter{number}' for number in range(1, 8)]
    for name in waiters:
        case.start(name, 'godot', kind='new')
        case.wait_ticket('godot', name)
    older = [] if case.mix == 'new' else ['older1', 'older2']
    for name in older:
        case.start(name, 'godot', kind='old')
        case.wait_for(lambda: case.length(f'{name}.polls') > 0, f'{name} to wait')
    case.stays(waiters[-1], 'A Godot job did not wait.')
    # One waiter is killed: its ticket stays behind and must hold nobody up.
    case.stop(waiters.pop(2))
    killed = case.pid('waiter3')
    served, holder = [], 'running'
    while len(served) < len(waiters) + len(older):
        case.stop(holder)   # killed as well: its slot is stale
        left = [name for name in waiters + older if name not in served]
        case.wait_for(lambda: any(map(case.has, left)), 'a waiting job to take the freed slot')
        holder = next(filter(case.has, left))
        served.append(holder)
    if [name for name in served if name not in older] != waiters:
        case.failures.append(f'[{case.label}] The jobs came as {waiters}, and got the slot as {served}.')
    if killed in case.tickets('godot') or case.tickets('godot'):
        case.failures.append(f'[{case.label}] Tickets were left: {list(case.tickets("godot").values())}')


def tickets(case: Case) -> None:
    # Tickets that hold nobody up: of a process that is gone, of one whose id is in use again, and of one that runs but looks no more.
    test, start = os.getpid(), round(processes.start_time(os.getpid()) * 1000)
    gone, reused, silent = (case.folder / f'godot.{name}.ticket' for name in (f'1.s1.999999.{start}', f'2.s1.{test}.{start - 60_000}', f'3.s1.{test}.{start}'))
    for file in (gone, reused, silent):
        file.touch()
    os.utime(silent, (1, 1))
    case.start('after', 'godot', kind='new')
    case.wait_holds('after', 'a Godot job behind three tickets that do not count')
    if gone.exists() or reused.exists() or not silent.exists():
        case.failures.append(f'[{case.label}] Not exactly the tickets of the ended processes were removed: {list(case.tickets("godot").values())}')
    # One that runs and looks does hold the next one up, also while the slot is free; an exclusive job too.
    case.stop('after')
    silent.unlink()
    living = case.folder / f'unity.7.s1.{test}.{start}.ticket'
    living.touch()
    os.utime(living, (time.time() + 3600,) * 2)
    case.start('second', 'unity', kind='new')
    case.wait_holds('second', 'a job that counts two slots to take the one that the job before it does not count')
    case.start('third', 'unity', kind='new')
    case.stays('third', 'A job took the slot that an earlier one waits for.')
    case.start('exclusive', 'unity', kind='new', exclusive=True)
    case.stays('exclusive', 'An exclusive job passed the earlier ones.')
    if case.lock_file('unity.wait').exists():
        case.failures.append(f'[{case.label}] An exclusive job closed the queue before its turn.')
    living.unlink()
    case.wait_holds('third', 'the next job once the earlier one is gone')
    case.wait_lock('unity.wait', 'exclusive', 'the exclusive job to have its turn')


CASES = {case.__name__: case for case in (order, tickets, compiling, together, first, extra, memory, checking, testing, slots, keep, measure, step, drain, race, stale, release)}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--case', choices=CASES, action='append')
    parser.add_argument('--mix', choices=MIXES, action='append')
    parser.add_argument('--timeout-seconds', type=float, default=300)
    parser.add_argument('--parallel', type=int, default=4)
    parser.add_argument('--clock-delay', type=int, default=0, help='milliseconds')
    parser.add_argument('--holder', type=Path, help=argparse.SUPPRESS)
    parser.parse_args(namespace=OPTIONS)
    if OPTIONS.holder:
        Holder(json.loads(OPTIONS.holder.read_text(encoding='utf-8'))).run()
    begin = time.monotonic()
    root = Path(tempfile.mkdtemp(prefix='liberafx-lock-slots-', dir=paths.scratch_root()))
    try:
        powershell = bool(shutil.which('pwsh'))
        module = root / 'EngineLock.psm1'
        module.write_text(old_module() if powershell else '', encoding='utf-8')
        has_old = module.stat().st_size > 0
        cases = [Case(name, mix, root / f'{name}-{mix}', module)
                 for mix in OPTIONS.mix or MIXES if mix == 'new' or has_old
                 for name in OPTIONS.case or CASES]
        with concurrent.futures.ThreadPoolExecutor(OPTIONS.parallel) as pool:
            failures = [failure for result in pool.map(Case.run, cases) for failure in result]
    finally:
        files.remove_tree(root, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if failures or not cases:
        return 1
    print(f"OK ({'; '.join(case.label for case in cases)}) in {time.monotonic() - begin:.0f}s: Unity runs share two slots, an exclusive job "
          'waits for all of them, the measuring lock keeps the machine quiet and gives the lock back while a long job drains, then keeps '
          'it until quiet; steps of running jobs are not held back; who waits longest is next; no engine run waits for a compile.')
    if not has_old:
        print('NOT CHECKED: beside the old PowerShell module (no PowerShell here, or no git history).')
    return 0


if __name__ == '__main__':
    sys.exit(main())
