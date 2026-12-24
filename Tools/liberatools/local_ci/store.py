"""Settings, the queue on disk and its states.

Every file is written under a temporary name and renamed, so a reader never sees half a file. Changes of state happen inside
Ci.locked(), because the runner and the commands of several agents write at the same time. The files have the form the older
PowerShell scripts wrote: both can read one queue."""
import contextlib
import ctypes
import datetime
import json
import os
import re
import subprocess
import time
import uuid
from pathlib import Path
from types import SimpleNamespace

from .. import files, processes

OPEN_STATES = ('waiting', 'testing', 'running', 'green', 'held')
GOOD_STATES = ('green', 'landed', 'passed')


class CannotRun(Exception):
    """The CI could not test: this says nothing about a request. later: it goes away by itself, so the requests wait again."""

    def __init__(self, text: str, later: bool = False):
        super().__init__(text)
        self.later = later


def default_settings(root: Path) -> dict:
    return {
        'collectMinutes': 15,          # how long a collected run waits for more requests, from the oldest one
        'maxBetween': 3,               # try and measure requests in a row before a collected run that is due
        'retest': 'affected',          # a pass on an earlier candidate counts while nothing that the test covers changed; or 'all'
        'keepRuns': 20,                # runs whose logs and captures are kept
        'branchPattern': 'batch/*',    # the only branches the runner may move
        'stepTimeoutMinutes': 360,     # one Select-Tests call, lock waits included
        'lockMinutes': 2,              # a command gives up after waiting this long for the queue; the runner logs it and goes on waiting
        'noRunnerMinutes': 10,         # `wait` gives up after this long without a live runner
        'pollSeconds': 2,
        'checkHandIns': True,          # `submit` runs the checks of a landing's first step; off: only the landing does
        'tellSeconds': 30,             # a command that takes long says this often what it does
        'worktree': str(root / 'wt'), 'work': str(root / 'work'),
        'godotBuildDir': str(root / 'godot'), 'unityProject': str(root / 'unity'),
        'unrealProject': ''}           # the .uproject made by `prepare`


class Ci:
    """One CI: its folder, its settings and the repository it works for."""

    def __init__(self, root: Path, repository: Path):
        self.root = files.full_path(root)
        for folder in ('requests', 'candidates', 'runs', 'stamps', 'tmp'):
            (self.root / folder).mkdir(parents=True, exist_ok=True)
        settings, file = default_settings(self.root), self.root / 'config.json'
        for name, value in (read_json(file) or {}).items():
            if name not in settings:
                raise ValueError(f"{file}: unknown setting '{name}'.")
            settings[name] = value
        if settings['retest'] not in ('all', 'affected'):
            raise ValueError(f"{file}: retest is 'all' or 'affected'.")
        self.config = SimpleNamespace(**settings)
        self.worktree, self.work = Path(self.config.worktree), Path(self.config.work)
        # The common git folder, not a checkout: an agent may delete the worktree the runner was started from.
        found = subprocess.run(['git', '-C', str(repository), 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                               capture_output=True, text=True, **processes.hidden_window())
        if found.returncode:
            raise ValueError(f'Not a git checkout: {repository}')
        self.git_dir = found.stdout.strip()
        self.runner: dict | None = None   # what runner.json says, in the runner's own process
        self.give_up: Path | None = None  # when this file appears, the running job stops waiting for a lock
        self.patient = False              # the runner: a result that it has must not be lost because others keep the queue busy
        self.doing = ''                   # what a command would say now, see tellSeconds
        self._depth = 0

    @contextlib.contextmanager
    def locked(self):
        """The queue belongs to this process until the block ends; a block inside another one is fine."""
        with contextlib.ExitStack() as held:
            if not self._depth:
                started = told = time.monotonic()
                before, self.doing = self.doing, 'waiting for the queue, which another command holds'
                limit = self.config.lockMinutes * 60
                while True:
                    try:
                        held.enter_context(open_alone(self.root / 'queue.lock'))
                        break
                    except OSError:
                        now = time.monotonic()
                        if now - started > limit and not self.patient:
                            raise TimeoutError(f"The queue stayed locked for {self.config.lockMinutes:g} minutes: {self.root / 'queue.lock'}") from None
                        if self.patient and now - told > min(60, limit):
                            told = now
                            self.log(f'Waiting for the queue, which somebody has held for {(now - started) / 60:.0f} min')
                        time.sleep(0.05)
                self.doing = before
            self._depth += 1
            try:
                yield
            finally:
                self._depth -= 1

    def log(self, text: str) -> None:
        line = f'{datetime.datetime.now():%Y-%m-%d %H:%M:%S} {text}'
        print(line, flush=True)
        with open(self.root / 'runner.log', 'a', encoding='utf-8', newline='\n') as file:
            file.write(line + '\n')

    def activity(self, text: str = '', child: int | None = None) -> None:
        """Says what the runner is doing, for `status`, and which process a later runner may have to stop (0: none any more)."""
        if self.runner is None:
            return
        if text:
            self.runner.update(activity=text, since=now(), suites=[])
        if child is not None:
            self.runner['child'] = {'pid': child, 'started': started_text(child)} if child else None
        write_json(self.root / 'runner.json', self.runner)

    def suite_ended(self, text: str) -> None:
        """A suite of the running tests has ended: in the log and in `status` at once, not only when the whole run ends."""
        self.log(f'  {text}')
        if self.runner is not None:
            self.runner['suites'] = [*listed(self.runner.get('suites')), text]
            self.activity()

    # --- Requests ----------------------------------------------------------------------------------------------------
    def file(self, request: str, name: str = '') -> Path:
        return self.root / 'requests' / request / name

    def has(self, request: str, name: str) -> bool:
        return self.file(request, name).exists()

    def taken_back(self, request: str) -> bool:
        """Withdrawn or rejected, also while the runner has not closed it yet."""
        return self.has(request, 'cancel') or self.has(request, 'rejected.json')

    def request(self, name: str) -> dict | None:
        found = read_json(self.file(name, 'request.json'))
        if not found:
            return None
        state = read_json(self.file(name, 'state.json')) or {}
        return {**found, **{field: state.get(field) or '' for field in ('state', 'detail', 'run', 'updated')},
                'reviewed': self.has(name, 'reviewed.json')}

    def named_request(self, name: str) -> dict:
        """A request as somebody typed it: 12 is 0012."""
        found = self.request(f'{int(name):04d}') if re.fullmatch('[0-9]+', name) else None
        if not found:
            raise ValueError(f"There is no request '{name}' in {self.root}.")
        return found

    def requests(self, *states: str) -> list[dict]:
        """In order of arrival: all of them, or those in the given states."""
        wanted = [name for name in self._names() if not states or (read_json(self.file(name, 'state.json')) or {}).get('state') in states]
        return [request for request in map(self.request, wanted) if request]

    def _names(self) -> list[str]:
        return sorted(item.name for item in os.scandir(self.root / 'requests') if item.name.isdecimal())


# --- Files -----------------------------------------------------------------------------------------------------------------
@contextlib.contextmanager
def open_alone(path: Path):
    """Holds a file that nobody else can open this way until the block ends or this process does, however it ends. OSError when
    somebody has it. On Windows this and PowerShell's [IO.File]::Open(..., 'None') keep each other out."""
    if processes.WINDOWS:
        from ctypes import wintypes
        api = ctypes.WinDLL('kernel32', use_last_error=True)
        api.CreateFileW.restype, api.CloseHandle.argtypes = wintypes.HANDLE, [wintypes.HANDLE]
        api.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        read_write, share_nothing, open_always = 0xC0000000, 0, 4
        handle = api.CreateFileW(str(path), read_write, share_nothing, None, open_always, 0, None)
        if handle == wintypes.HANDLE(-1).value:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            yield
        finally:
            api.CloseHandle(handle)
    else:
        import fcntl
        with open(path, 'a') as file:
            fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
            yield


def now() -> str:
    return datetime.datetime.now().astimezone().isoformat()


def seconds(text: str) -> float:
    """A written time as seconds since 1970."""
    return datetime.datetime.fromisoformat(text).timestamp()


def age_minutes(text: str) -> float:
    return (time.time() - seconds(text)) / 60


def _patiently(action):
    """On Windows a reader that has the file open for a moment blocks the writer, and the other way round."""
    for _ in range(200):
        try:
            return action()
        except PermissionError:
            time.sleep(0.025)
    return action()


def write_text(path: Path, text: str) -> None:
    temporary = path.with_name(f'{path.name}.{uuid.uuid4().hex[:8]}.tmp')
    temporary.write_text(text, encoding='utf-8', newline='\n')
    _patiently(lambda: os.replace(temporary, path))


def write_json(path: Path, value: dict) -> None:
    write_text(path, json.dumps(value, indent=2, ensure_ascii=False))


def read_json(path: Path) -> dict | None:
    """None when there is no such file."""
    try:
        return json.loads(_patiently(lambda: path.read_text(encoding='utf-8-sig')))
    except FileNotFoundError:
        return None


def listed(value) -> list:
    """The PowerShell scripts wrote a list of one text as the text alone."""
    return value if isinstance(value, list) else [value] if value else []


# --- States ----------------------------------------------------------------------------------------------------------------
def set_state(ci: Ci, request: str, state: str, detail: str = '', run: str = '') -> None:
    from . import git
    with ci.locked():
        write_json(ci.file(request, 'state.json'), {'state': state, 'detail': detail, 'run': run, 'updated': now()})
        # A closed request needs no ref any more, except a landed one: stacked work still names its commits.
        if state not in (*OPEN_STATES, 'landed'):
            git.run(ci, 'update-ref', '-d', f'refs/liberafx-ci/requests/{request}', check=False)


def add_request(ci: Ci, fields: dict) -> str:
    """Writes a new request as a whole folder, so a half-written one is never picked up."""
    from . import git
    with ci.locked():
        name = f'{1 + max(map(int, ci._names()), default=0):04d}'
        new = ci.root / 'requests' / f'new-{name}'
        files.remove_tree(new)
        new.mkdir()
        write_json(new / 'state.json', {'state': 'waiting', 'detail': '', 'run': '', 'updated': now()})
        write_json(new / 'request.json', {'id': name, **fields, 'submitted': now()})
        git.run(ci, 'update-ref', f'refs/liberafx-ci/requests/{name}', fields['commit'])   # keeps the commit when its branch goes
        new.rename(ci.file(name))
        return name


def close_request(ci: Ci, request: str, state: str, headline: str, more: dict | None = None) -> None:
    """Ends a request for good, with its result."""
    write_result(ci, request, state, headline, more or {})
    set_state(ci, request, state, headline, (more or {}).get('run', ''))
    ci.log(f'Request {request}: {state} - {headline}')


def without_closed(ci: Ci, requests: list[dict]) -> list[dict]:
    """Closes the requests of a list that were withdrawn or rejected, and those stacked on one that will not land. Returns the
    others, without those that wait for a held one."""
    others = []
    for request in requests:
        name = request['id']
        if ci.has(name, 'cancel'):
            close_request(ci, name, 'cancelled', 'withdrawn')
            continue
        if rejected := read_json(ci.file(name, 'rejected.json')):
            close_request(ci, name, 'rejected', f"rejected at review: {rejected['note']}")
            continue
        below = [found for found in map(ci.request, listed(request.get('stackedOn'))) if found]
        gone = [found for found in below if found['state'] in ('failed', 'blocked', 'conflict', 'cancelled', 'rejected')]
        held = [found for found in below if found['state'] == 'held']
        if gone:
            close_request(ci, name, 'blocked', f"it is stacked on request {gone[0]['id']}, which is {gone[0]['state']}. "
                                               'Fix that one, rebase this work onto the fix and hand both in again.')
        elif held:
            text = f"waits for request {held[0]['id']}, which is held"
            if request['detail'] != text:
                set_state(ci, name, 'waiting', text)
        else:
            others.append(request)
    return others


# --- Results ---------------------------------------------------------------------------------------------------------------
def write_result(ci: Ci, request: str, state: str, headline: str, more: dict) -> None:
    asked = ci.request(request)
    result = {'id': request, 'kind': asked['kind'], 'state': state, 'commit': asked['commit'], 'branch': asked['branch'],
              'headline': headline, 'finished': now(), **more}
    write_json(ci.file(request, 'result.json'), result)
    write_text(ci.file(request, 'result.txt'), format_result(result))


def format_result(result: dict) -> str:
    lines = [f"Request {result['id']}: {result['state'].upper()} - {result['headline']}"]

    def details(entry: dict) -> None:
        lines.extend(f"    {step['outcome']:<6} on {step['on']} ({step['commit']})  {step['log']}" for step in listed(entry.get('evidence')))
        lines.extend(f'    | {line}' for line in listed(entry.get('excerpt')))
    if failures := listed(result.get('failures')):
        lines.append('\nFailed because of this request:')
        for failure in failures:
            lines.append(f"  {failure['test']}")
            if failure.get('proof'):
                lines.append(f"    {failure['proof']}")
            if failure.get('guess'):
                lines.append(f"    feature graph: {failure['guess']}")
            details(failure)
    if notes := listed(result.get('notes')):
        lines.append('\nNot from any request; the coordinator decides with review --accept-notes:')
        for note in notes:
            lines.append(f"  {note['test']}: {note['text']}")
            details(note)
    if repaired := listed(result.get('repaired')):
        lines += ['\nFailed earlier in this run, and was repaired:', *(f'  {text}' for text in repaired)]
    if kept := listed(result.get('kept')):
        lines.append(f'\nNot run again, {len(kept)} name(s) that passed on an earlier candidate:')
        lines.extend(f"  {entry['test']}{' without ' + ', '.join(entry['but']) if entry['but'] else ''}: passed on {entry['commit'][:9]}, run {entry['run']}" for entry in kept)
    if excerpt := listed(result.get('excerpt')):
        lines += ['', *(f'  | {line}' for line in excerpt)]
    for name, title in (('retest', '\nRetest'), ('tested', 'Tested commit'), ('tests', 'Tests'), ('logs', 'Logs'), ('captures', 'Captures'),
                        ('rebase', 'Work stacked on this commit')):
        if result.get(name):
            lines.append(f'{title}: {result[name]}')
    return '\n'.join(lines)


# --- The runner, as others see it ------------------------------------------------------------------------------------------
def started_text(pid: int) -> str:
    start = processes.started_at(pid)
    return start.isoformat() if start else now()


def is_process(pid: int, started: str) -> bool:
    """The system reuses process ids: the start time tells the two apart."""
    start = processes.start_time(pid)
    return start is not None and abs(start - seconds(started)) < 2


def runner_state(ci: Ci) -> dict:
    """runner.json, with alive; only that before the first runner."""
    runner = read_json(ci.root / 'runner.json') or {}
    return {**runner, 'alive': bool(runner) and is_process(runner['pid'], runner['started'])}
