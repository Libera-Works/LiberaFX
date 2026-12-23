"""Throw-away repositories and private queues for Tools/Test-LocalCi.py: a World has the commands of the local CI, run as an agent
runs them, and stub_select_tests.py in place of Select-Tests."""
import json
import re
import subprocess
import sys
import time
from collections.abc import Callable
from pathlib import Path
from types import SimpleNamespace

from .. import engine_run, processes

BATCH = 'batch/1'
SMOKES = 'Plugins/Godot/Tests/smokes.json'
GODOT_SOURCE = 'Plugins/Godot/src/extension.cpp'


def check(condition, what: str) -> None:
    if not condition:
        raise AssertionError(f'expected: {what}')


# unreal-ship needs an engine, but no test of that kind has to be selected with it.
SUITES = {'docs-links': {}, 'native-fixture-ctest': {}, 'unity-compile': {}, 'unreal-ship': {'engine': 'Unreal'}, 'unreal-5.8': {'engine': 'Unreal58'},
          'unreal-ship-clean': {'engine': 'Unreal58'}, 'unity-7': {'engine': 'Unity7'}}


class World:
    """A repository with features a..e and net1, and the branch batch/1 checked out in its own worktree (as the coordinator's is)."""

    def __init__(self, folder: Path, tools: Path):
        self.folder, self.tools = folder, tools
        self.repo, self.root, self.batch = folder / 'repo', folder / 'ci', folder / 'batch'
        self.variables = {'LIBERAFX_CI_ROOT': None, 'GIT_DIR': None, 'GIT_WORK_TREE': None, 'GIT_INDEX_FILE': None,
                          'LIBERAFX_LOCK_DIR': str(folder / 'locks'), 'LIBERAFX_LOCK_WAIT_LOG': None, 'LIBERAFX_ENGINE_SLOTS': None, 'LIBERAFX_COMPILES_FIRST': None,
                          'MSBUILDDISABLENODEREUSE': None, 'DOTNET_CLI_USE_MSBUILD_SERVER': None,   # the CI has to set them itself
                          'LIBERAFX_MEASURE_PROGRAMS': 'none', 'LIBERAFX_MEASURE_SAMPLE_SECONDS': '0.1'}
        self.runners: list[subprocess.Popen] = []
        self.repo.mkdir(parents=True)
        self.root.mkdir()
        self.git('init', '-q', '-b', 'main')
        for setting in (('user.name', 'Test'), ('user.email', 'test@example.invalid'), ('core.autocrlf', 'false'), ('gc.auto', '0')):
            self.git('config', *setting)
        start = {SMOKES: '{ "smokes": {\n  "a": {},\n  "b": {},\n  "c": {},\n  "d": {},\n  "e": {}\n} }\n', GODOT_SOURCE: '// version 1\n',
                 'Tests/Program.cs': '"--net1"\n', 'Tools/test-impact.json': json.dumps({'suites': SUITES}), 'shared.txt': 'one\ntwo\nthree\n',
                 'Tools/Select-Tests.py': (tools / 'liberatools/local_ci/stub_select_tests.py').read_text(encoding='utf-8'),
                 **{f'features/{name}.txt': 'fine\n' for name in ('a', 'b', 'c', 'd', 'e', 'net1')}}
        self.write(self.repo, start)
        self.git('add', '-A')
        self.git('commit', '-q', '-m', 'start')
        self.git('branch', BATCH)
        self.git('worktree', 'add', '-q', str(self.batch), BATCH)
        self.config()

    # --- The repository ---------------------------------------------------------------------------------------------
    def git(self, *arguments: str, at: Path | None = None) -> str:
        done = subprocess.run(['git', '-C', str(at or self.repo), *arguments], capture_output=True, text=True, encoding='utf-8',
                              env=engine_run.environment(self.variables))
        check(done.returncode == 0, f'git {arguments} works: {done.stderr}')
        return done.stdout.strip()

    @staticmethod
    def write(folder: Path, texts: dict[str, str]) -> None:
        for path, text in texts.items():
            (folder / path).parent.mkdir(parents=True, exist_ok=True)
            (folder / path).write_text(text, encoding='utf-8', newline='\n')

    def change(self, name: str, texts: dict[str, str], start: str = BATCH) -> str:
        """A commit on its own branch."""
        self.git('checkout', '-q', '-B', name, start)
        self.write(self.repo, texts)
        self.git('add', '-A')
        self.git('commit', '-q', '-m', f'change {name}')
        return self.git('rev-parse', 'HEAD')

    def move_batch(self, texts: dict[str, str]) -> str:
        """A commit by hand in the batch worktree."""
        self.write(self.batch, texts)
        self.git('add', '-A', at=self.batch)
        self.git('commit', '-q', '-m', 'moved by hand', at=self.batch)
        return self.head()

    def head(self) -> str:
        return self.git('rev-parse', BATCH)

    def in_batch(self, path: str) -> str:
        return self.git('show', f'{BATCH}:{path}')

    # --- The CI ------------------------------------------------------------------------------------------------------
    def command(self, *arguments: str, tools: Path | None = None) -> list[str]:
        place = ['--root', str(self.root), '--repo', str(self.repo)]
        return [sys.executable, str((tools or self.tools) / 'LocalCi.py'), arguments[0], *place, *arguments[1:]]

    def ci(self, *arguments: str) -> SimpleNamespace:
        """A command as an agent runs it: in its own process."""
        done = subprocess.run(self.command(*arguments), capture_output=True, text=True, encoding='utf-8', errors='replace',
                              env=engine_run.environment(self.variables, {'PYTHONIOENCODING': 'utf-8'}))
        return SimpleNamespace(code=done.returncode, text=done.stdout + done.stderr)

    def good(self, *arguments: str) -> str:
        done = self.ci(*arguments)
        check(done.code == 0, f'{arguments} ends with 0: {done.text}')
        return done.text

    def submit(self, name: str, *tests: str) -> str:
        text = self.good('submit', '--commit', name, '--batch', BATCH, '--by', name, *(['--tests', ','.join(tests)] if tests else []))
        return re.search(r'Request (\d+)', text)[1]

    def try_run(self, name: str, test: str) -> str:
        return re.search(r'Try run (\d+)', self.good('try', '--commit', name, '--tests', test))[1]

    def review(self, *names: str) -> None:
        for name in names:
            self.good('review', '--id', name)

    def run_once(self) -> str:
        return self.good('run', '--once')

    def start_runner(self, tools: Path | None = None) -> subprocess.Popen:
        log = open(self.folder / f'runner-{len(self.runners)}.log', 'wb')
        with log:
            self.runners.append(subprocess.Popen(self.command('run', tools=tools), stdout=log, stderr=log, stdin=subprocess.DEVNULL,
                                                 env=engine_run.environment(self.variables), **processes.hidden_window()))
        return self.runners[-1]

    def stop_runner(self, runner: subprocess.Popen) -> None:
        self.ci('stop', '--now')
        runner.wait(PATIENCE)

    def config(self, **values) -> None:
        self.write(self.root, {'config.json': json.dumps({'pollSeconds': 0.3, **values})})

    def json(self, path: str) -> dict:
        """A reader can get in the way of the CI's renaming, and the other way round."""
        for _ in range(100):
            try:
                return json.loads((self.root / path).read_text(encoding='utf-8'))
            except PermissionError:
                time.sleep(0.02)
        raise AssertionError(f'{path} stays locked')

    def state(self, name: str) -> str:
        return self.json(f'requests/{name}/state.json')['state']

    def detail(self, name: str) -> str:
        return self.json(f'requests/{name}/state.json')['detail']

    def result(self, name: str) -> dict:
        return self.json(f'requests/{name}/result.json')

    def is_state(self, **wanted: str) -> None:
        """is_state(green=a) or is_state(green=(a, b))."""
        for state, names in wanted.items():
            for name in [names] if isinstance(names, str) else names:
                check(self.state(name) == state, f'request {name} is {state}, it is {self.state(name)} ({self.detail(name)})')

    def told(self) -> str:
        """The runner's log."""
        log = self.root / 'runner.log'
        return log.read_text(encoding='utf-8') if log.is_file() else ''

    def calls(self) -> list[str]:
        """One "<commit> <tests>" for each run of tests."""
        log = self.root / 'work/calls.log'
        return log.read_text(encoding='utf-8').splitlines() if log.is_file() else []

    def close(self) -> None:
        for runner in self.runners:
            if runner.poll() is None:
                processes.stop_tree(runner.pid)
                runner.wait(PATIENCE)
        if (self.root / 'runner.json').is_file():
            runner = self.json('runner.json')
            for process in filter(None, (runner, runner['child'])):
                # Only one that a scenario left behind; its id may belong to somebody else by now.
                started = processes.started_at(process['pid'])
                if started and started.astimezone().isoformat()[:19] == process['started'][:19] or started and started.isoformat()[:19] == process['started'][:19]:
                    processes.stop_tree(process['pid'])


PATIENCE = 180   # seconds; a wait ends as soon as the thing happens, so only a busy PC and a real fault need them


def wait_until(condition: Callable[[], bool], what: str, seconds: float = PATIENCE) -> None:
    """For what stays once it is there. It looks every 0.15 s, so a state that the runner leaves at once goes by unseen: wait for its log then."""
    deadline = time.monotonic() + seconds
    while not condition():
        check(time.monotonic() < deadline, f'in {seconds} s: {what}')
        time.sleep(0.15)
