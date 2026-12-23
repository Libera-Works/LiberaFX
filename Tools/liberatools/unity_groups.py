"""Several Unity verifications in one editor start (docs/design/unity-shared-editor.md): which ones, in which order, what each one
did, and what a failure in the shared editor means. run-unity-verifications.py runs them; the editor side is
Plugins/Unity/Editor/Tests/LiberaVerification.cs."""
import dataclasses
import itertools
import json
import os
import random
import re
from pathlib import Path

from . import engine_run, test_skips

METHOD = 'LiberaFx.Unity.Editor.LiberaVerification.RunGroup'
SIZE = 8             # members of one editor
START_SECONDS = 300  # the editor's own start, before the first member begins
SWITCH = 'LIBERAFX_UNITY_GROUPS'   # off: each verification starts its own editor
STATE = 'depends on state'
# A>B>C is the verification C after A and B in one editor; >C is C in an editor of its own.
THEN = '>'


def split_sequence(name: str) -> list[str]:
    return [part for part in name.split(THEN) if part]


@dataclasses.dataclass
class Outcome:
    """What one member did in the shared editor."""
    method: str
    state: str = 'not run'   # not run, begun (the editor ended or was stopped during it), ended
    code: int = 1
    why: str = ''
    seconds: float = 0
    reports: list[Path] = dataclasses.field(default_factory=list)

    @property
    def passed(self) -> bool:
        return self.state == 'ended' and self.code == 0


def make_groups(methods: list[str], entries: dict[str, dict], seed: int) -> list[list[str]]:
    """The members in a new order for every seed, so that a state one of them leaves meets another one each time. Those that draw have
    other editor arguments than those that do not. Those that go through Play mode or the editor's loop stay apart: Play mode loads the
    scripts anew, which would clear what the others leave in statics. Groups of one are no groups."""
    order, groups = random.Random(seed), []
    for kind in itertools.product((True, False), (False, True)):
        members = sorted(method for method in methods if can_share(entries[method]) and tuple(bool(entries[method].get(key)) for key in ('draws', 'loop')) == kind)
        order.shuffle(members)
        count = -(-len(members) // SIZE)
        groups += [members[number::count] for number in range(count)]
    return [group for group in groups if len(group) > 1]


def can_share(entry: dict) -> bool:
    return bool(entry.get('group')) and entry.get('graphics', True) is True and not any(entry.get(key) for key in ('skip', 'driver', 'freshProject', 'after', 'timed', 'manual'))


def leave_out_covered(methods: list[str], entries: dict[str, dict]) -> tuple[list[str], list[str]]:
    """The methods to run, and those left out because everything they would run ("coveredByGroups") runs in groups anyway."""
    def covered(method: str) -> bool:
        parts = entries[method].get('coveredByGroups', [])
        return bool(parts) and all(part in methods and can_share(entries[part]) for part in parts)
    return [method for method in methods if not covered(method)], [method for method in methods if covered(method)]


def write_order(file: Path, report: Path, members: list[dict]) -> None:
    report.unlink(missing_ok=True)
    engine_run.write_json(file, {'report': str(report), 'members': members})


def read_outcomes(report: Path, methods: list[str]) -> dict[str, Outcome]:
    """Also while the editor writes, and after it was stopped in the middle of a line: a line that is not whole does not count, so
    its member has begun and not ended, which is red."""
    outcomes = {method: Outcome(method) for method in methods}
    for line in report.read_bytes().split(b'\n') if report.is_file() else []:
        try:
            row = json.loads(line.decode('utf-8-sig'))
        except ValueError:   # cut off, also inside a character, or the empty end
            continue
        outcomes[row['method']] = Outcome(row['method'], 'begun', why='no whole result in the report') if row['why'] == 'begin' else \
            Outcome(row['method'], 'ended', row['code'], row['why'], row['seconds'], [Path(path) for path in row['reports']])
    return outcomes


def split_log(log: Path, methods: list[str]) -> dict[str, list[str]]:
    """Each member's part of the shared editor's log. What stands before the first one belongs to nobody."""
    parts, mine = {method: [] for method in methods}, None
    for line in test_skips.read_log(log) if log.is_file() else []:
        if match := re.match(r'LIBERA-VERIFICATION begin (\S+)', line):
            mine = parts.get(match[1])
        if mine is not None:
            mine.append(line)
    return parts


class Watch:
    """The time limit of each member, not of the whole editor."""

    def __init__(self, report: Path, limits: dict[str, float], clock):
        self.report, self.limits, self.clock = report, limits, clock
        self.at, self.since = '', clock()

    def __call__(self) -> str:
        outcomes = read_outcomes(self.report, list(self.limits))
        now = next((method for method, outcome in outcomes.items() if outcome.state == 'begun'), '')
        done = f"{now} {sum(outcome.state == 'ended' for outcome in outcomes.values())}"
        if done != self.at:
            self.at, self.since = done, self.clock()
        return 'timeout' if self.clock() - self.since >= self.limits.get(now, START_SECONDS) else ''


def verdict(in_group: Outcome, before: list[str], alone: bool) -> tuple[bool, str]:
    """After a red group each member ran again alone: whether it passes, and what to say when only one of the two runs was red."""
    after = ', '.join('.'.join(method.split('.')[-2:]) for method in before) or 'nothing'
    if alone and in_group.passed or in_group.state == 'not run':   # the editor ended before its turn: only the run alone counts
        return alone, ''
    if alone:
        how = in_group.why if in_group.state == 'begun' else f'exit {in_group.code}{f", {in_group.why}" if in_group.why else ""}'
        return False, f'{STATE}: red in one editor after {after} ({how}), green alone'
    return False, f'{STATE}: red alone, green in one editor after {after}' if in_group.passed else ''


def sequence(before: list[str], method: str) -> str:
    return THEN.join([*before, method]) if before else THEN + method


def switched_on() -> bool:
    return os.environ.get(SWITCH) != 'off'
