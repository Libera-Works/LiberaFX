"""Starts a built editor with fresh settings, opens one of its bundled samples over loopback MCP and saves a picture of only that
graph, with its metadata, in a new local folder. Windows only: the editor names its endpoint on a named pipe.

  python Tools/Capture-PrivateDocumentation.py --editor-exe C:/isolated/LiberaFx.exe --output-directory C:/isolated/docs-capture

Nothing is published. The endpoint's token is never printed."""
import argparse
import base64
import json
import os
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
from collections.abc import Iterator
from pathlib import Path

from liberatools import engine_run, processes

SAMPLES = ('SolarSystem.lfxproj', 'Fireworks.lfxproj')
NOT_VISIBLE = 'The active graph view is not visible.'
START_SECONDS, CLOSE_SECONDS = 15, 5


class CaptureFailed(Exception):
    """The message says why."""


def local_path(text: str) -> Path:
    path = Path(text)
    if not path.is_absolute() or path.drive.startswith('\\\\'):
        raise ValueError
    return path.resolve()


def free_ports(count: int) -> list[int]:
    sockets = [socket.create_server(('127.0.0.1', 0)) for _ in range(count)]
    ports = [opened.getsockname()[1] for opened in sockets]
    for opened in sockets:
        opened.close()
    return ports


# --- The editor --------------------------------------------------------------------------------------------------------
def retry(process: subprocess.Popen, what: str, attempt) -> object:
    """attempt again and again until it raises no OSError, as long as the editor runs, for a short time."""
    deadline = time.monotonic() + START_SECONDS
    while True:
        try:
            return attempt()
        except OSError as error:
            if process.poll() is not None or time.monotonic() >= deadline:
                raise CaptureFailed(f'The isolated editor {what}.') from error
            time.sleep(0.2)


def read_pipe(process_id: int) -> dict:
    """What the editor tells the user who started it. The pipe's name holds the process id, so it is this editor."""
    with open(rf'\\.\pipe\LiberaFx.Editor.Debug.{process_id}', 'rb', buffering=0) as pipe:
        return json.loads(b''.join(iter(lambda: pipe.read(4096), b'')).decode('utf-8-sig'))


def listening(process_id: int, port: int) -> None:
    """The token goes only to the editor itself: the port must be its own, not one that another program took meanwhile."""
    for line in subprocess.run(['netstat', '-ano', '-p', 'TCP'], capture_output=True, text=True, errors='replace').stdout.splitlines():
        words = line.split()
        if len(words) == 5 and words[1:3] == [f'127.0.0.1:{port}', '0.0.0.0:0'] and words[4] == str(process_id):
            return
    raise ConnectionError


def connect(process: subprocess.Popen, port: int) -> tuple[str, str]:
    """The endpoint and its token, once the editor listens."""
    endpoint = f'http://127.0.0.1:{port}/mcp'
    said = retry(process, 'did not name its endpoint', lambda: read_pipe(process.pid))
    if said.get('mcpEndpoint') != endpoint or not (said.get('mcpToken') or '').strip():
        raise CaptureFailed('The isolated editor did not name the expected loopback endpoint.')
    retry(process, 'did not open its loopback MCP listener', lambda: listening(process.pid, port))
    return endpoint, said['mcpToken']


def close(process: subprocess.Popen) -> None:
    """Asks the window to close; an editor that stays is ended."""
    if process.poll() is None:
        subprocess.run(['taskkill', '/PID', str(process.pid)], capture_output=True)   # without /F: WM_CLOSE
        try:
            process.wait(CLOSE_SECONDS)
        except subprocess.TimeoutExpired:
            processes.stop_tree(process.pid)
            process.wait()


# --- MCP ---------------------------------------------------------------------------------------------------------------
class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_):
        return None


class Tools:
    """The editor's MCP tools. No proxy and no redirect: the token stays on this machine."""

    def __init__(self, endpoint: str, token: str):
        self.endpoint, self.count = endpoint, 0
        self.headers = {'X-LiberaFx-Token': token, 'Accept': 'application/json, text/event-stream', 'Content-Type': 'application/json; charset=utf-8'}
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect)

    def call(self, name: str, **arguments) -> list[dict]:
        self.count += 1
        asked = {'jsonrpc': '2.0', 'id': self.count, 'method': 'tools/call', 'params': {'name': name, 'arguments': arguments}}
        try:
            with self.opener.open(urllib.request.Request(self.endpoint, json.dumps(asked).encode(), self.headers), timeout=10) as reply:
                body, kind = reply.read().decode('utf-8'), reply.headers.get_content_type()
        except (OSError, urllib.error.URLError) as error:
            raise CaptureFailed(f'The MCP call {name} failed: {error}') from error
        if kind == 'text/event-stream':
            body = [line for line in body.splitlines() if line.startswith('data: ')][-1][6:]
        answer = json.loads(body)
        content = answer.get('result', {}).get('content') or []
        if answer.get('error') or answer.get('result', {}).get('isError'):
            message = answer['error']['message'] if answer.get('error') else next(texts(content), '')
            raise CaptureFailed(f'The MCP call {name} failed: {message}')
        return content


def texts(content: list[dict]) -> Iterator[str]:
    return (part['text'] for part in content if part.get('type') == 'text')


def capture(tools: Tools, sample: Path) -> tuple[bytes, str]:
    """The picture and its metadata as the editor wrote it."""
    tools.call('libera_graph_open_project', path=str(sample))
    for attempts_left in range(15, -1, -1):
        try:
            content = tools.call('libera_graph_capture_documentation', sample=sample.name, frameAll=True)
            break
        except CaptureFailed as error:
            if not attempts_left or NOT_VISIBLE not in str(error):
                raise
            time.sleep(0.2)
    image = next((part.get('data') for part in content if part.get('type') == 'image' and part.get('mimeType') == 'image/png'), None)
    metadata = next(texts(content), '{}')
    facts = json.loads(metadata)
    if not image or facts.get('sample') != sample.name or facts.get('scope') != 'graph-viewport-only' or facts.get('enginePlaybackVerified') is not False:
        raise CaptureFailed('The capture does not hold the expected image and graph-only metadata.')
    return base64.b64decode(image), metadata


def run(editor: Path, output: Path, sample_name: str) -> None:
    sample = editor.parent / 'Assets/Samples' / sample_name
    if not editor.is_file() or not sample.is_file() or output.exists():
        raise CaptureFailed('Name a built editor with the bundled sample and a new output directory.')
    output.mkdir(parents=True)
    port, preview_port = free_ports(2)
    process = engine_run.start([str(editor)], cwd=editor.parent, env=engine_run.environment({
        'LIBERAFX_DATA_ROOT': str(output / 'editor-data'), 'LIBERAFX_MCP_DEBUG': '1', 'LIBERAFX_DEBUG_ISOLATED_INSTANCE': '1',
        'LIBERAFX_MCP_DEBUG_PORT': str(port), 'LIBERAFX_PREVIEW_DEBUG_PORT': str(preview_port)}))
    try:
        image, metadata = capture(Tools(*connect(process, port)), sample)
        (output / f'{sample.stem}.png').write_bytes(image)
        (output / f'{sample.stem}.json').write_bytes(metadata.encode())
    finally:
        close(process)
    print(f'Captured {sample_name} in {output} (only the graph viewport).')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--editor-exe', type=local_path, required=True, help='a built editor, as an absolute path on a local drive')
    parser.add_argument('--output-directory', type=local_path, required=True, help='a new folder, as an absolute path on a local drive')
    parser.add_argument('--sample', choices=SAMPLES, default=SAMPLES[0])
    options = parser.parse_args()
    engine_run.open_output()
    if os.name != 'nt':
        print('This capture runs on Windows only.', file=sys.stderr)
        return 1
    try:
        with processes.children_end_with_me():
            run(options.editor_exe, options.output_directory, options.sample)
    except CaptureFailed as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
