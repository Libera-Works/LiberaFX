"""Sends one command to a running development game through its isolated spool folder (docs/design/live-game-sessions.md).

  python Invoke-LiveGameSession.py --endpoint-directory <the folder with endpoint.json> --operation list
  python Invoke-LiveGameSession.py ... --operation create --compiled-package <converter output .lfxp> --label "My effect"
  python Invoke-LiveGameSession.py ... --operation replace --target <a target of list> --compiled-package <.lfxp>
  python Invoke-LiveGameSession.py ... --operation end|destroy --target <a target of list>

Prints the game's answer as JSON. Exits 1 when the game refuses, or does not answer in time: then the command may still have been
carried out, so list before you create again. Needs Python 3.12 and nothing else."""
import argparse
import base64
import json
import os
import re
import sys
import time
import uuid
from pathlib import Path

MAX_PACKAGE = 16 * 1024 * 1024
TARGET = re.compile('[0-9a-fA-F]{16}:[0-9a-fA-F]{16}')


class Refused(Exception):
    """The message says why."""


def is_link(path: Path) -> bool:
    return path.is_symlink() or path.is_junction()


def absolute(text: str) -> Path:
    path = Path(text)
    if not path.is_absolute():
        raise ValueError
    return path


def read_package(package: Path | None) -> str:
    if not package or package.suffix != '.lfxp':
        raise Refused('Name a converter-produced .lfxp with --compiled-package.')
    if is_link(package) or package.stat().st_size > MAX_PACKAGE:
        raise Refused('The package is a link or larger than 16 MiB.')
    return base64.b64encode(package.read_bytes()).decode()


def ticks() -> int:
    """.NET's clock (100 ns since the year 1), which the editor counts with too: the game refuses a number that is not above the last one."""
    return 621_355_968_000_000_000 + time.time_ns() // 100


def make_command(options: argparse.Namespace, session: str) -> dict:
    command = {'protocol': 1, 'session': session, 'sequence': str(ticks()), 'operation': options.operation, 'target': options.target or '',
               'label': options.label, 'policy': 'restart'}
    if options.operation in ('create', 'replace'):
        command['packageBase64'] = read_package(options.compiled_package)
    if options.operation not in ('create', 'list') and not TARGET.fullmatch(options.target or ''):
        raise Refused('Name an exact target that list or create returned for this session.')
    return command


def publish(folder: Path, command: dict) -> None:
    """Puts request.json there as a whole, and never over another tool's command."""
    request, temporary = folder / 'request.json', folder / f'client-{uuid.uuid4().hex}.tmp'
    try:
        temporary.write_text(json.dumps(command, separators=(',', ':'), ensure_ascii=False), encoding='utf-8', newline='\n')
        if os.name == 'nt':
            os.rename(temporary, request)   # fails when there is one
        else:
            os.link(temporary, request)     # a rename would replace it here
    except FileExistsError as error:
        raise Refused('The endpoint already has a command. Only one connected local tool is supported.') from error
    finally:
        temporary.unlink(missing_ok=True)


def answer_to(folder: Path, command: dict, seconds: int) -> dict:
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            response = json.loads((folder / 'response.json').read_bytes().decode('utf-8-sig'))
            if (response.get('session'), str(response.get('sequence'))) == (command['session'], command['sequence']):
                return response
        except (OSError, ValueError):
            pass   # not there yet, or the game writes it at this moment
        time.sleep(0.05)
    raise Refused('No answer to this command before the timeout. It may still have been carried out: list before you create again.')


def send(options: argparse.Namespace) -> dict:
    folder = options.endpoint_directory
    if is_link(folder):
        raise Refused('Linked endpoints are not supported.')
    endpoint = json.loads((folder / 'endpoint.json').read_bytes().decode('utf-8-sig'))
    if endpoint.get('protocol') != 1 or endpoint.get('transport') != 'isolated-local-spool':
        raise Refused('This endpoint is not supported.')
    command = make_command(options, endpoint['session'])
    publish(folder, command)
    return answer_to(folder, command, options.timeout_seconds)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--endpoint-directory', type=absolute, required=True, help='an absolute path')
    parser.add_argument('--operation', choices=('list', 'create', 'replace', 'end', 'destroy'), required=True)
    parser.add_argument('--target')
    parser.add_argument('--compiled-package', type=absolute, help='an absolute path')
    parser.add_argument('--label', default='Tool live effect')
    parser.add_argument('--timeout-seconds', type=int, choices=range(1, 121), default=15, metavar='1..120')
    options = parser.parse_args()
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    try:
        response = send(options)
    except (Refused, OSError, ValueError, KeyError) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    print(json.dumps(response, indent=2, ensure_ascii=False))
    if response.get('result') != 'Ok':
        print(f"FAIL: the game refused: {response.get('result')}: {response.get('error')}", file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
