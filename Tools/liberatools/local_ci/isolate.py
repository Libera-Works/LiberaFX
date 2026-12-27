"""Who caused a failure. Only the failed tests run again, and every verdict rests on runs that differ in one thing: the same commit
again, the commit the candidate was built on, or the candidate with one request more."""
import concurrent.futures
import dataclasses
import re
from pathlib import Path

from .. import test_selection
from . import build, git, store, tests
from .git import Candidate
from .store import CannotRun, Ci
from .tests import Item, evidence


class RunFolder:
    """runs/<time>: the logs of one run, a numbered folder for each step."""

    def __init__(self, ci: Ci, name: str):
        self.name, self.path, self._steps = name, ci.root / 'runs' / name, 0

    def step(self, what: str) -> Path:
        self._steps += 1
        return self.path / f'{self._steps:02d}-{what}'


class TakenBack(Exception):
    """A request of the candidate was rejected or withdrawn during the search: what is left needs a new candidate anyway."""


class Repaired(Exception):
    """Every failure that is still open has a waiting request that says it repairs it: no cause is needed, but a candidate with these requests."""

    def __init__(self, requests: list[dict], told: list[str]):
        super().__init__(', '.join(told))
        self.requests, self.told = requests, told


# --- Failed tests ----------------------------------------------------------------------------------------------------------
def _still_needed(ci: Ci, candidate: Candidate, failed: list[Item]) -> None:
    """TakenBack or Repaired when nobody needs the next answer of the search any more."""
    if any(ci.taken_back(own.request['id']) for own in candidate.steps):
        raise TakenBack
    open_items = [item for item in failed if item.verdict in ('', 'request')]
    # What is in the candidate had its try, and what does not fit on it cannot have one.
    tried = {each.request['id'] for each in [*candidate.steps, *candidate.conflicts]}
    waiting = {request['id']: request for request in ci.requests('waiting') if request['kind'] == 'land' and request['id'] not in tried
               and request['branch'] == candidate.steps[0].request['branch'] and not ci.taken_back(request['id'])}
    chosen, told = {}, []
    for item in open_items:
        for name, request in waiting.items():
            names = store.listed(request.get('repairs'))
            below = [other for other in store.listed(request['stackedOn']) if other not in tried and ci.request(other)['state'] not in ('green', 'landed')]
            if (item.key in names or all(test in names or tests.every(test) in names for test in item.tests)) and all(other in waiting for other in below):
                chosen.update({other: waiting[other] for other in [*below, name]})
                told.append(f'{item.key} by request {name}')
                break
        else:
            return
    if chosen:
        raise Repaired([chosen[name] for name in sorted(chosen)], told)


def _probe(ci: Ci, candidate: Candidate, commit: str, items: list[Item], step: Path, what: str, failed: list[Item]) -> set[str]:
    """Runs the items' tests on a commit and returns the keys of those that fail there. Select-Tests stops after the first suite
    that fails, so what did not get its turn runs again without the ones already known. failed: every item of the search; see _still_needed."""
    fails: set[str] = set()
    waiting, times = list(items), 0
    while True:
        wanted: dict[str, list[str]] = {}
        for item in waiting:
            # A test that a later request adds is not there yet and cannot fail here.
            wanted[item.key] = [test for test in item.tests if git.test_exists(ci, commit, test) or not git.test_exists(ci, candidate.commit, test)]
            if not wanted[item.key]:
                item.evidence.append(evidence('absent', what, commit))
        waiting = [item for item in waiting if wanted[item.key]]
        if not waiting:
            return fails
        _still_needed(ci, candidate, failed)
        times += 1
        folder = step if times == 1 else step.with_name(f'{step.name}-{times}')
        run = tests.run_tests(ci, commit, tests.joined([test for item in waiting for test in wanted[item.key]]), folder, what)
        unknown = []
        for item in waiting:
            # The same test failed, or its whole suite did (then this test did not pass either).
            same = any(found.key == item.key or found.suite == item.suite and f'suite:{item.suite}' in (found.key, item.key) for found in run.failed)
            if not same and set(item.tests) & set(run.not_run):
                unknown.append(item)
                continue
            if same:
                fails.add(item.key)
            item.evidence.append(evidence('fails' if same else 'passes', what, commit, run.log))
        if len(unknown) == len(waiting):
            raise CannotRun(f'the failed tests could not be run again; see {run.log}')
        waiting = unknown


def _suspects(selections: list[dict], item: Item) -> tuple[list[int], str]:
    """The feature graph's guess among the requests that can still be the cause: which one selects this test by its own files (3),
    through a feature that depends on them (2), or because it runs every test of the kind (1). All of the best, and why the
    first is one."""
    best, best_score, best_text = [], 0, ''
    for index in range(item.low + 1, item.high + 1):
        selection, score, text = selections[index - 1], 0, ''
        for test in item.tests:
            kind, _, name = test.partition(':')
            for why in selection['why']:
                if name != '*' and name not in why['tests'].get(kind, []):
                    continue
                value = 2 if '] smoke of ' in why['reason'] else 3
                if value > score:
                    score = value
                    text = f"{test} <- {why['reason']}" + (f" <- {', '.join(why['files'][:3])}" if why.get('files') else '')
            if not score and (test in selection['tests'] or tests.every(test) in selection['tests']):
                score, text = 1, f'{test} <- this change selects it without naming a feature'
        if score > best_score:
            best, best_score, best_text = [index], score, text
        elif score and score == best_score:
            best.append(index)
    return best, best_text


def find_causes(ci: Ci, candidate: Candidate, items: list[Item], folder: RunFolder, base_text: str) -> None:
    """Gives every failed item its verdict; one of verdict 'request' also high (the number of the request that brings the failure)
    and the proof. TakenBack and Repaired end the search early; the verdicts 'intermittent' and 'older' given until then hold."""
    steps = candidate.steps
    again = _probe(ci, candidate, candidate.commit, items, folder.step('rerun'), 'the same candidate, unchanged rerun', items)
    for item in items:
        item.verdict = 'request' if item.key in again else 'intermittent'
    rest = [item for item in items if item.verdict == 'request']
    if rest:
        what = f'{base_text}, without any of these requests'
        before = _probe(ci, candidate, candidate.base, rest, folder.step('without-requests'), what, items)
        for item in rest:
            item.verdict = 'older' if item.key in before else 'request'
        rest = [item for item in rest if item.verdict == 'request']

    selections: list[dict] = []
    for item in rest:
        item.low, item.high = 0, len(steps)
    if rest and len(steps) > 1:
        build.set_worktree(ci, candidate.commit, folder.path)   # the newest feature graph names the most
        selections = [tests.select(ci, step.before, step.commit) if step.before != step.commit else {'tests': [], 'why': []} for step in steps]
        for item in rest:
            suspects, why = _suspects(selections, item)
            if suspects:
                item.guess = f"request {steps[suspects[0] - 1].request['id']}: {why}"
    while open_items := [item for item in rest if item.high - item.low > 1]:
        item = open_items[0]
        suspects, _ = _suspects(selections, item)
        # The pair around the suspect first; a wrong guess moves the bounds past it. Several that are as likely are halved, and
        # without any the rest is.
        index = suspects[len(suspects) // 2] if suspects else 0
        at = index - 1 if index and index - 1 > item.low else index if index and index < item.high else (item.low + item.high) // 2
        inside = [other for other in open_items if other.low < at < other.high]
        fails = _probe(ci, candidate, steps[at - 1].commit, inside, folder.step(f'first-{at}'), base_text + _with(candidate, at), items)
        for other in inside:
            if other.key in fails:
                other.high = at
            else:
                other.low = at
    for item in rest:
        item.proof = f"Passes on {base_text}{_with(candidate, item.low)}, fails with request {steps[item.high - 1].request['id']} added."


def _with(candidate: Candidate, count: int) -> str:
    names = ', '.join(step.request['id'] for step in candidate.steps[:count])
    return f' with request(s) {names}' if names else ''


# --- Files and engine tests in no feature ----------------------------------------------------------------------------------
_BROKEN = 'the check itself'


@dataclasses.dataclass
class _Check:
    gaps: list[str]
    commit: str
    log: Path
    tail: list[str]


def _check(ci: Ci, commit: str, folder: Path) -> _Check:
    """Select-Tests --check on a commit: the files and engine tests that are in no feature, and the scripts for one system only."""
    log = folder / f'check-{git.short(commit)}.log'
    code, lines, tail = tests.check(ci, commit, log)
    return _Check(_gaps_in(code, lines), commit, log, tail)


def _gaps_in(code: int, lines: list[str]) -> list[str]:
    gaps: list[str] = []
    if code:
        refusals = [line for line in lines if line.startswith('FAIL:')]
        # Files stand on lines of their own, engine tests at the end of the line.
        gaps = [line.strip() for line in lines if re.match(r'  \S', line)] if refusals else []
        for line in refusals:
            gaps += line.partition('under unassigned: ')[2].split(', ') if 'under unassigned: ' in line else []
    return gaps or [_BROKEN] if code else []   # _BROKEN: a manifest that cannot be read, for example


@dataclasses.dataclass
class Gap:
    request: str          # whose fault it is; '' when the batch had the gap before any of them
    gaps: list[str]
    proof: str
    evidence: list[dict]
    excerpt: list[str]


def find_gaps(ci: Ci, candidate: Candidate, folder: Path, base_text: str) -> list[Gap]:
    """The check on the whole candidate, before its tests. A gap belongs to the request after which it stayed open, so one that a
    later request closes is nobody's."""
    last = _check(ci, candidate.commit, folder)
    # It ended without naming anything. As with a test, nobody is blamed before the same commit failed twice.
    if _BROKEN in last.gaps:
        last = _check(ci, candidate.commit, folder.with_name(f'{folder.name}-again'))
    found, still_open = [], last.gaps
    checks = {last.commit: last}
    for index, step in reversed(list(enumerate(candidate.steps))):
        if not still_open:
            return found
        if step.before not in checks:
            checks[step.before] = _check(ci, step.before, folder)
        before, name, on = checks[step.before], step.request['id'], base_text + _with(candidate, index)
        mine = [gap for gap in still_open if gap not in before.gaps]
        still_open = [gap for gap in still_open if gap in before.gaps]
        if mine:
            found.append(Gap(name, mine, f'Not there on {on}, there with request {name} added.',
                             [evidence('fails', 'the candidate', last.commit, last.log), evidence('passes', on, before.commit, before.log)], _gap_lines(mine, last)))
    if still_open:
        base = checks[candidate.base]
        found.append(Gap('', still_open, '', [evidence('fails', 'the candidate', last.commit, last.log), evidence('fails', base_text, base.commit, base.log)],
                         _gap_lines(still_open, last)))
    return found


def problems_at_submit(ci: Ci, before: str, commit: str) -> list[str]:
    """What a landing would find in its first step, before any test: files in no feature, and tests that cannot be selected. Only what
    is not there on the commit before as well."""
    def look(at: str) -> dict[str, list[str]]:
        """Each problem with its lines."""
        if not git.object_id(ci, at, tests.SELECTOR):
            return {}
        with tests.apart(ci, at) as run, concurrent.futures.ThreadPoolExecutor() as pool:
            check = pool.submit(run, '--check')
            code, _, errors = run('--base', before, '--head', at, '--no-uncommitted', '--selection-json', 'selection.json')
            found = {'the selection': ['Select-Tests cannot select the tests:', *errors[-3:]]} if code else {}
            code, lines, errors = check.result()
            return {gap: _gap_text([gap], [*lines, *errors][-10:]) for gap in _gaps_in(code, lines)} | found
    new = look(commit)
    if new:
        old = look(before)
        new = {problem: text for problem, text in new.items() if problem not in old}
    # As in find_gaps(): nobody is blamed for a script that broke without naming a file before it did so twice.
    if {_BROKEN, 'the selection'} & new.keys():
        again = look(commit)
        new = {problem: text for problem, text in new.items() if problem in again}
    return [line for text in new.values() for line in text]


def _gap_lines(gaps: list[str], last: _Check) -> list[str]:
    return _gap_text(gaps, last.tail)


def _gap_text(gaps: list[str], tail: list[str]) -> list[str]:
    if _BROKEN in gaps:
        return tail
    return [gap if gap.endswith(test_selection.SYSTEM_SCRIPT_NOTE) else f'in no feature of Tools/test-features.json: {gap}' for gap in gaps[:15]]
