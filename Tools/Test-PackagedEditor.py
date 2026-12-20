"""Starts a published editor once and waits until its main window shows a laid-out graph (#338): the check of the desktop
packages on Windows, macOS and Linux (there under xvfb-run). It needs no project, setting or network: the editor runs as an
isolated debug instance with an empty data folder, and tells its window's state through its debug pipe and its MCP server.

  python Tools/Test-PackagedEditor.py out/Editor
  python Tools/Test-PackagedEditor.py "LIBERA FX.app/Contents/MacOS" --seconds 120

Exit 1 = it ended, or showed no window in time; its output and its data folder's logs are printed. Only the process this
script started is stopped."""
import argparse
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

from liberatools import crash_dialogs, files, packaging, processes


def free_port() -> int:
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        return listener.getsockname()[1]


def read_session(pid: int) -> dict | None:
    """What the debug pipe says (DebugSessionPipe.cs); None while there is no pipe yet."""
    name = f'LiberaFx.Editor.Debug.{pid}'
    try:
        if sys.platform == 'win32':
            with open(rf'\\.\pipe\{name}', 'rb') as pipe:
                data = pipe.read()
        else: # .NET's named pipes are Unix sockets in the temporary folder
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as pipe:
                pipe.settimeout(5)
                pipe.connect(os.path.join(os.environ.get('TMPDIR') or '/tmp', f'CoreFxPipe_{name}'))
                data = b''.join(iter(lambda: pipe.recv(65536), b''))
        return json.loads(data)
    except (OSError, ValueError):
        return None


def call_tool(session: dict, name: str) -> tuple[str | None, str]:
    """(result, why not) of an MCP tool without arguments."""
    body = {'jsonrpc': '2.0', 'id': 1, 'method': 'tools/call', 'params': {'name': name, 'arguments': {}}}
    request = urllib.request.Request(session['mcpEndpoint'], json.dumps(body).encode(), {
        'X-LiberaFx-Token': session['mcpToken'], 'Content-Type': 'application/json',
        'Accept': 'application/json, text/event-stream'})
    try:
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(request, timeout=20) as response:
            text = response.read().decode()
    except (OSError, urllib.error.URLError) as error:
        return None, str(error)
    lines = [line[5:] for line in text.splitlines() if line.startswith('data:')]
    answer = json.loads(lines[-1] if lines else text)
    result = answer.get('result', {})
    content = ''.join(part.get('text', '') for part in result.get('content', []))
    if 'error' in answer or result.get('isError'):
        return None, content or json.dumps(answer.get('error'))
    return content, ''


def start_editor(folder: Path, seconds: float) -> str:
    program = folder / ('LiberaFx.exe' if sys.platform == 'win32' else 'LiberaFx')
    if not program.is_file():
        raise packaging.PackagingFailed(f'{program} does not exist.')
    crash_dialogs.disable_crash_dialogs()
    with tempfile.TemporaryDirectory(prefix='liberafx-start-', ignore_cleanup_errors=True) as root:
        data, log = Path(root, 'data'), Path(root, 'output.log')
        data.mkdir()
        environment = dict(os.environ, LIBERAFX_DATA_ROOT=str(data), LIBERAFX_MCP_DEBUG='1', LIBERAFX_DEBUG_ISOLATED_INSTANCE='1',
            LIBERAFX_PREVIEW_LOOPBACK_ONLY='1', LIBERAFX_MCP_DEBUG_PORT=str(free_port()), LIBERAFX_PREVIEW_DEBUG_PORT=str(free_port()))
        started = time.monotonic()
        with log.open('wb') as output:
            editor = subprocess.Popen([str(program)], cwd=folder, env=environment, stdin=subprocess.DEVNULL, stdout=output, stderr=output)
        try:
            why, session = 'its debug pipe never opened', None
            while time.monotonic() - started < seconds:
                if editor.poll() is not None:
                    why = f'it ended with exit code {editor.returncode} {crash_dialogs.crash_note(editor.returncode)}'.rstrip()
                    break
                session = session or read_session(editor.pid)
                if session:
                    state, why = call_tool(session, 'libera_debug_graph_state')
                    if state is not None:
                        return f'{program} started: its window shows a graph after {time.monotonic() - started:.1f} s ({state[:200]})'
                time.sleep(0.5)
            else:
                why = f'no window with a graph within {seconds:.0f} s: {why}'
            print(log.read_text(errors='replace')[-8000:])
            for report in sorted(data.rglob('*')):
                if report.is_file() and report.suffix in ('.log', '.txt', '.json') and report.stat().st_size < 200_000:
                    print(f'--- {report.relative_to(data)}\n{report.read_text(errors="replace")[-4000:]}')
            raise packaging.PackagingFailed(f'{program} did not start: {why}')
        finally:
            if editor.poll() is None:
                processes.stop_tree(editor.pid)
            editor.wait(30)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folder', type=files.full_path, help='the published editor: Editor, or LIBERA FX.app/Contents/MacOS')
    parser.add_argument('--seconds', type=float, default=90, help='how long it may take (90)')
    options = parser.parse_args()
    return packaging.run_command(lambda: print(start_editor(options.folder, options.seconds)))


if __name__ == '__main__':
    sys.exit(main())
