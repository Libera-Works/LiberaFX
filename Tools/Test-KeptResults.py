"""Checks that a green result is taken over only while nothing has changed (Tools/liberatools/kept_results.py, Tools/Keep-Result.py).

Seconds: small throw-away checkouts. One input of every kind is changed at a time."""
import contextlib
import os
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path
from unittest import mock

from liberatools import engine_run, fixture_cache, kept_results, paths, processes

FILES = {'.gitignore': 'obj/\n*.user\n', 'data/read.txt': 'read 1', 'data/sub/deep.txt': 'deep 1', 'data/child.txt': 'child 1', 'data/other.txt': 'other 1', 'docs/page.md': 'page 1'}


def check(condition: object, what: str) -> None:
    if not condition:
        raise AssertionError(f'expected: {what}')


class World:
    """A checkout."""

    def __init__(self, folder: Path):
        self.repo = folder / 'repo'
        for path, text in FILES.items():
            self.write(path, text)
        self.git('init', '-q')
        self.commit()

    def write(self, path: str, text: str) -> None:
        (self.repo / path).parent.mkdir(parents=True, exist_ok=True)
        (self.repo / path).write_text(text)

    def git(self, *arguments: str) -> None:
        subprocess.run(['git', '-C', str(self.repo), '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'core.autocrlf=false', *arguments], check=True,
                       stdin=subprocess.DEVNULL, capture_output=True)

    def commit(self) -> None:
        self.git('add', '-A')
        self.git('commit', '-q', '--allow-empty', '-m', 'x')


@contextlib.contextmanager
def changed(file: Path, text: str | None):
    """The file has another content, or is gone (None), or is new."""
    before = file.read_bytes() if file.is_file() else None
    file.parent.mkdir(parents=True, exist_ok=True)
    file.unlink(missing_ok=True) if text is None else file.write_text(text)
    try:
        yield
    finally:
        file.unlink(missing_ok=True) if before is None else file.write_bytes(before)
    

def whole(root: Path) -> None:
    """The key of an engine suite: every file, and what is named beside the checkout."""
    world, other = World(root / 'one'), World(root / 'two')
    engine, tools = root / 'engine.exe', {'tool:test': '1'}
    engine.write_text('engine 1')
    for each in (world, other):
        for path in ('Content/a.uasset', 'Saved/log.txt', 'Plugins/P/Binaries/p.dll'):
            (each.repo.parent / 'project' / path).parent.mkdir(parents=True, exist_ok=True)
            (each.repo.parent / 'project' / path).write_text(path if path.startswith('Content') else str(each.repo))

    def key(world: World = world, command: str = 'run', tools: dict[str, str] = tools) -> dict[str, str]:
        project = world.repo.parent / 'project'
        return kept_results.whole_checkout(world.repo, [f'{command} --repo {world.repo} --project {project}'], kept_results.Places(repo=world.repo, project=project),
                                           {'engine': engine, 'project': project}, tools)
    first = key()
    check(first == key() and first == key(other), f'the same content gives the same key, also in another checkout: {[name for name in first if first[name] != key(other).get(name)]}')
    for path in FILES:
        if path != '.gitignore':
            with changed(world.repo / path, 'new'):
                check(key() != first, f'{path} is in the key of an engine suite')
    for what, file in (('a new file', world.repo / 'new.txt'), ('an ignored file', world.repo / 'x.user'), ('the engine', engine), ('the project', world.repo.parent / 'project/Content/a.uasset')):
        with changed(file, 'new'):
            check(key() != first, f'{what} is in the key of an engine suite')
    with changed(world.repo.parent / 'project/Saved/log.txt', 'new'):
        check(key() == first, 'what an engine writes into its project is not')
    check(key(command='walk') != first and key(tools={'tool:test': '2'}) != first, 'the command and the tools are in the key')
    with mock.patch.dict(os.environ, {'LIBERAFX_SOMETHING': '1'}):
        check(key() != first, 'the variables are in the key')
    engine.unlink()
    try:
        key()
        check(False, 'a missing engine gives no key')
    except fixture_cache.Unknown:
        pass


def age_and_modes(root: Path) -> None:
    store, result = kept_results.Store(root / 'store'), kept_results.Kept('1234567890abc', time.time(), 5)
    store.keep('suite', {'a': '1'}, {'project': '1'}, result)
    check(store.find('suite', {'a': '1'}, {'project': '1'}.get) == result, 'the same parts and the same project: taken')
    check(not store.find('suite', {'a': '2'}, {'project': '1'}.get) and not store.find('suite', {'a': '1'}, {'project': '2'}.get) and not store.find('other', {'a': '1'}, {'project': '1'}.get),
          'another part, another state of the project that it stages, or another suite: not taken')
    with mock.patch.object(kept_results.time, 'time', lambda now=time.time: now() + 8 * 86400):
        check(not store.find('suite', {'a': '1'}, {'project': '1'}.get), 'a result of last week is not taken')
    store.forget('suite')
    check(not store.find('suite', {'a': '1'}, {'project': '1'}.get), 'after a red result the green ones are gone')
    with mock.patch.dict(os.environ, {kept_results.VARIABLE: 'of'}):
        try:
            kept_results.mode()
        except ValueError:
            return
        check(False, 'a wrong mode is refused')


def one_command(root: Path) -> None:
    """Tools/Keep-Result.py on this checkout."""
    given, count = root / 'given.txt', root / 'count'
    given.write_text('1')
    environment = engine_run.environment({kept_results.FOLDER: str(root / 'store'), kept_results.VARIABLE: None, 'PYTHONIOENCODING': 'utf-8'})

    def run(body: str = '', *options: str) -> tuple[int, bool, str]:
        before = len(count.read_text()) if count.exists() else 0
        done = subprocess.run([sys.executable, str(paths.REPOSITORY / 'Tools/Keep-Result.py'), '--name', 'test', '--read', f'given={given}', *options, '--', sys.executable, '-c',
                               f'open({str(count)!r}, "a").write("x"); {body}'], capture_output=True, text=True, encoding='utf-8', env=environment, stdin=subprocess.DEVNULL)
        return done.returncode, len(count.read_text()) > before, done.stdout + done.stderr
    check(run()[:2] == (0, True), 'the command runs')
    again = run()
    check(again[:2] == (0, False) and 'KEPT test: kept: green on commit' in again[2], f'then it is taken over and says so: {again}')
    check(run('', '--all-fresh')[1], '--all-fresh runs it')
    given.write_text('2')
    check(run()[1], 'a file that was named has changed')
    for body, code in (('import sys; sys.exit(4)', 4), ('print("LIBERA-SKIP {x} y")', 0)):
        check(run(body)[:2] == (code, True) and run(body)[:2] == (code, True), f'never kept: {body}')


def main() -> int:
    engine_run.open_output()
    os.environ.pop(kept_results.VARIABLE, None)
    scenarios: list[Callable[[Path], None]] = [whole, age_and_modes, one_command]
    wrong = 0
    for scenario in scenarios:
        begin = time.monotonic()
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
            try:
                scenario(Path(folder).resolve())
                print(f'OK   {scenario.__name__} ({time.monotonic() - begin:.1f}s)')
            except AssertionError as error:
                wrong += 1
                print(f'FAIL {scenario.__name__}: {error}')
    return 1 if wrong else 0


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
