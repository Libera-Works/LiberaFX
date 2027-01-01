"""Loud skips (#280). A test that cannot run its body (a fixture argument, a GPU feature or a platform is missing) never
returns success silently: it logs one line
  LIBERA-SKIP [<test>] {<condition>} <reason>       (Unreal: the test names itself)
  LIBERA-SKIP {<condition>} <reason>                (Unity verification, Godot smoke: the runner knows the test)
and the runner reports it as SKIP, with its name, in its final table. <condition> names what is missing, such as
argument:LiberaDrawOrderFixtures or gpu:sm5; a machine that has it runs the body.
Select-Tests engine runs set LIBERAFX_REQUIRE_NO_SKIPS=1: there a skip fails the run unless Tools/test-skip-allowlist.json
lists its engine, test and condition (each entry with its reason). A missing fixture argument is never allowlisted (the
runners pass every fixture), and an obsolete test is deleted or rewritten, not allowlisted. Runners started by hand only
report skips."""
import dataclasses
import json
import os
import re
from collections.abc import Iterable
from pathlib import Path

from . import paths

_LINE = re.compile(r'LIBERA-SKIP (?:\[(?P<test>[^\]]+)\] )?\{(?P<condition>[^}]+)\} ?(?P<reason>.*)$', re.IGNORECASE)


@dataclasses.dataclass
class Skip:
    test: str
    condition: str
    reason: str = ''


def runs_again(skip: Skip) -> bool:
    """True for an Unreal test that skips in the main run because run-ue-tests runs it in an editor of its own afterwards: after
    a restart (#280), or without a graphics device (#390)."""
    condition = skip.condition.lower()
    return condition.startswith('two-step:') or condition == 'rhi:null'


def read_log(path: Path) -> list[str]:
    """The lines of an engine log, whatever Unicode form it has."""
    data = path.read_bytes()
    encoding = 'utf-16' if data[:2] in (b'\xff\xfe', b'\xfe\xff') else 'utf-8-sig'
    return data.decode(encoding, errors='replace').replace('\r\n', '\n').replace('\r', '\n').split('\n')


def find_skips(lines: Iterable[str], test: str = '') -> list[Skip]:
    """The skips logged in lines, each once. test names them when the line does not (Unity, Godot)."""
    found: dict[tuple[str, str], Skip] = {}
    for line in lines:
        if match := _LINE.search(line):
            name = match['test'] or test
            # Unreal adds "[file(line)]" to what a test logs.
            reason = re.sub(r'\s*\[[^\]]*\(\d+\)\]\s*$', '', match['reason']).strip()
            found.setdefault((name.lower(), match['condition'].lower()), Skip(name, match['condition'], reason))
    return list(found.values())


def read_allowlist(path: Path | None = None) -> list[dict]:
    path = path or paths.REPOSITORY / paths.SKIP_ALLOWLIST
    return json.loads(path.read_text(encoding='utf-8-sig')).get('skips', []) if path.is_file() else []


def unallowed_skips(engine: str, skips: list[Skip], allowlist: list[dict] | None = None) -> list[Skip]:
    """The skips that fail this run: none unless LIBERAFX_REQUIRE_NO_SKIPS is set, then every skip the allowlist does not
    name (engine, test and condition all match; test may end in * for a prefix)."""
    if os.environ.get('LIBERAFX_REQUIRE_NO_SKIPS') != '1':
        return []
    entries = read_allowlist() if allowlist is None else allowlist

    def allowed(skip: Skip) -> bool:
        return any(entry['engine'].lower() == engine.lower() and entry['condition'].lower() == skip.condition.lower() and
                   (entry['test'].lower() == skip.test.lower() or
                    entry['test'].endswith('*') and skip.test.startswith(entry['test'].rstrip('*'))) for entry in entries)
    return [skip for skip in skips if not allowed(skip)]
