"""Checks the helpers for live game sessions (Runtime/tools/Invoke-LiveGameSession.py, New-LiveGameSessionRoot.py). A thread plays
the game's end of the spool folder; the real one is tested by the native and engine tests."""
import base64
import json
import os
import re
import stat
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

from liberatools import files, paths, processes

SCRIPTS = paths.REPOSITORY / 'Runtime/tools'
TARGET = '00000000000000ab:0000000000000001'
failures = []


def check(condition, message: str) -> None:
    if not condition:
        failures.append(message)


def call(script: str, *arguments) -> tuple[int, str]:
    done = subprocess.run([sys.executable, str(SCRIPTS / script), *map(str, arguments)], capture_output=True, env=os.environ | {'PYTHONIOENCODING': 'utf-8'})
    return done.returncode, (done.stdout + done.stderr).decode('utf-8')


class Game:
    """Answers one request; before that it leaves an old answer and a half-written one."""

    def __init__(self, folder: Path, result: str = 'Ok', answers: bool = True):
        self.folder, self.result, self.answers, self.request = folder, result, answers, None
        (folder / 'endpoint.json').write_text(json.dumps({'protocol': 1, 'session': 's1', 'transport': 'isolated-local-spool'}))
        (folder / 'response.json').write_text(json.dumps({'session': 's1', 'sequence': '1', 'result': 'Ok'}))
        self.thread = threading.Thread(target=self.play, daemon=True)
        self.thread.start()

    def play(self) -> None:
        request, deadline = self.folder / 'request.json', time.monotonic() + 15
        while not request.exists():
            if time.monotonic() > deadline:
                return
            time.sleep(0.01)
        self.request = json.loads(request.read_text(encoding='utf-8'))
        request.unlink()
        if self.answers:
            (self.folder / 'response.json').write_text('{"session":')
            time.sleep(0.15)
            (self.folder / 'response.json').write_text(json.dumps({'session': 's1', 'sequence': self.request['sequence'], 'result': self.result, 'error': 'why', 'instances': ['é']}), encoding='utf-8')


def sessions(root: Path) -> None:
    folder, package = root / 'spool', root / 'fx.lfxp'
    folder.mkdir()
    package.write_bytes(b'LFXP\x00\xff')

    def send(*arguments, seconds: int = 10, **play) -> tuple[int, str, dict]:
        game = Game(folder, **play)
        code, text = call('Invoke-LiveGameSession.py', '--endpoint-directory', folder, '--timeout-seconds', seconds, '--operation', *arguments)
        game.thread.join(0.5 if game.request is None and code == 1 else 20)
        return code, text, game.request or {}
    before = time.time()
    code, text, request = send('create', '--compiled-package', package, '--label', 'Größe')
    check(code == 0 and json.loads(text)['instances'] == ['é'], f'Live session: the answer to this command is printed: {code} {text}')
    sequence = request.pop('sequence')
    check(request == {'protocol': 1, 'session': 's1', 'operation': 'create', 'target': '', 'label': 'Größe', 'policy': 'restart',
                      'packageBase64': base64.b64encode(package.read_bytes()).decode()}, f'Live session: the command {request}')
    # The editor counts with .NET ticks; another clock would make the game refuse the later of the two tools.
    check(abs(int(sequence) / 1e7 - 62_135_596_800 - before) < 60, f'Live session: the sequence {sequence} is not .NET ticks')
    code, text, request = send('destroy', '--target', TARGET, result='NotFound')
    check(code == 1 and 'refused: NotFound: why' in text and request['target'] == TARGET and 'packageBase64' not in request, f'Live session: a refusal is a failure: {text}')
    code, text, _ = send('list', seconds=1, answers=False)
    check(code == 1 and 'No answer' in text and 'list before you create again' in text, f'Live session: no answer: {text}')
    check(sorted(item.name for item in folder.iterdir()) == ['endpoint.json', 'response.json'], 'Live session: no temporary file stays')


def refusals(root: Path) -> None:
    folder, package, large = root / 'spool', root / 'fx.lfxp', root / 'large.lfxp'
    folder.mkdir()
    package.write_bytes(b'x')
    with open(large, 'wb') as file:
        file.truncate(16 * 1024 * 1024 + 1)
    endpoint = {'protocol': 1, 'session': 's1', 'transport': 'isolated-local-spool'}

    def refuse(reason: str, *arguments, code: int = 1, where=folder) -> None:
        got, text = call('Invoke-LiveGameSession.py', '--endpoint-directory', where, '--timeout-seconds', '1', '--operation', *arguments)
        check(got == code and reason in text and 'Traceback' not in text, f"Live session: expected '{reason}' ({code}), got {got}: {text}")
        check(not list(folder.glob('client-*')), 'Live session: a refused command leaves a file.')
    refuse('endpoint.json', 'list')
    for change in ({'protocol': 2}, {'transport': 'network'}):
        (folder / 'endpoint.json').write_text(json.dumps(endpoint | change))
        refuse('not supported', 'list')
    (folder / 'endpoint.json').write_text(json.dumps(endpoint))
    refuse('--compiled-package', 'create')
    refuse('converter-produced', 'create', '--compiled-package', folder / 'endpoint.json')
    refuse('16 MiB', 'create', '--compiled-package', large)
    refuse('--compiled-package', 'create', '--compiled-package', 'fx.lfxp', code=2)
    refuse('exact target', 'end')
    refuse('exact target', 'destroy', '--target', TARGET + '0')
    refuse('--endpoint-directory', 'list', where='spool', code=2)
    (folder / 'request.json').write_text('another tool')
    refuse('already has a command', 'list')
    check((folder / 'request.json').read_text() == 'another tool', "Live session: another tool's command was replaced.")
    (folder / 'request.json').unlink()
    if processes.WINDOWS:
        subprocess.run(['cmd', '/c', 'mklink', '/J', str(root / 'link'), str(folder)], capture_output=True, check=True)
    else:
        (root / 'link').symlink_to(folder)
    refuse('Linked', 'list', where=root / 'link')
    code, text = call('New-LiveGameSessionRoot.py', root / 'link/new')
    check(code == 1 and 'not a link' in text and not (folder / 'new').exists(), f'Session root: a linked parent is refused: {text}')
    os.unlink(root / 'link') if not processes.WINDOWS else os.rmdir(root / 'link')


def session_root(root: Path) -> None:
    new = root / 'new'
    code, text = call('New-LiveGameSessionRoot.py', new)
    check(code == 0 and text.strip() == str(new), f'Session root: {code} {text}')
    (new / 'file').write_text('')
    if processes.WINDOWS:
        # A right that the folder above gets later does not reach it.
        subprocess.run(['icacls', str(root), '/grant', '*S-1-1-0:(OI)(CI)R'], capture_output=True, check=True)
        for place, inherited in ((new, ''), (new / 'file', '(I)')):
            rights = subprocess.run(['icacls', str(place)], capture_output=True).stdout.decode('oem', 'replace').replace(str(place), '')
            entries = re.findall(r'\S+:((?:\(\w+(?:,\w+)*\))+)', rights)
            check(entries == ['(OI)(CI)(F)' if not inherited else '(I)(F)'], f'Session root: only this user, full control: {rights}')
        # The folder's own list is protected and the change above did not touch it. Windows sets the flag itself for a folder that is
        # made with its rights; without our P the change above would still leave a trace (D:PAI), so the whole text is compared.
        subprocess.run(['icacls', str(new), '/save', str(root / 'rights')], capture_output=True, check=True)
        saved = (root / 'rights').read_text('utf-16-le').splitlines()[-1]
        check(re.fullmatch(r'D:P\(A;OICI;FA;;;S-1-[\d-]+\)', saved), f'Session root: the rights are not protected: {saved}')
    else:
        check(stat.S_IMODE(new.stat().st_mode) == 0o700, 'Session root: the mode is not 0700')
    for path, expected in {new: 1, root / 'none/new': 1, 'relative': 1, '--help': 2}.items():
        check(call('New-LiveGameSessionRoot.py', path)[0] == expected, f'Session root: {path} is refused')
    check(not (root / 'none').exists() and (new / 'file').is_file(), 'Session root: a refusal changes nothing')


def main() -> int:
    root = Path(tempfile.mkdtemp(prefix='liberafx-live-', dir=paths.scratch_root()))
    try:
        for case in (sessions, refusals, session_root):
            (root / case.__name__).mkdir()
            case(root / case.__name__)
    finally:
        files.remove_tree(root, ignore_errors=True)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print('OK: the live game session helpers, with a thread as the game.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
