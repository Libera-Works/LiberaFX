"""The runner. One at a time; it collects requests, tests them together, takes out what breaks and hands the green rest to landing.py.
Nothing counts before its candidate file or result is written, so a runner that dies leaves only work to do again."""
import contextlib
import dataclasses
import hashlib
import os
import shutil
import subprocess
import sys
import time
import traceback
from pathlib import Path

from .. import processes, quiet
from . import build, git, isolate, kept, landing, store, tests
from .git import Candidate, Tip
from .isolate import RunFolder
from .store import CannotRun, Ci
from .tests import Item

TOOLS = Path(__file__).resolve().parents[2]
COMMAND = TOOLS / 'LocalCi.py'


def _new_run(ci: Ci) -> RunFolder:
    while True:
        folder = RunFolder(ci, time.strftime('%Y%m%d-%H%M%S'))
        try:
            folder.path.mkdir()
            return folder
        except FileExistsError:
            time.sleep(0.3)


# --- A collected run -------------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Outcome:
    """Every test has a verdict. causes: the failed items that a request brought; without any the candidate is green."""
    causes: list[Item]
    notes: list[dict]
    log: Path
    repaired: isolate.Repaired | None = None   # these requests belong into the candidate before anybody looks for causes


def _note(test: str, verdict: str, text: str, evidence: list[dict], excerpt: list[str]) -> dict:
    return {'test': test, 'verdict': verdict, 'text': text, 'evidence': evidence, 'excerpt': excerpt}


def _test_candidate(ci: Ci, candidate: Candidate, wanted: list[str], folder: RunFolder, base_text: str) -> Outcome:
    todo, notes, step = wanted, [], folder.path
    while todo:
        step = folder.step('candidate')
        run = tests.run_tests(ci, candidate.commit, todo, step, f'candidate of {candidate.names}')
        for text in run.second_attempts:
            name = f"fixtures: {text.partition(' (')[0]}"
            if name not in {note['test'] for note in notes}:
                outcomes = [tests.evidence(outcome, f'the candidate, attempt {number}', run.commit, run.log) for number, outcome in ((1, 'fails'), (2, 'passes'))]
                notes.append(_note(name, 'intermittent', 'intermittent: this step of the fixtures failed and passed at its second attempt', outcomes, [text]))
        if not run.failed:
            break
        # Already noted and failing again: it stands before the tests that still wait for their turn (fixtures, a build), so
        # they would never get one.
        for note in notes:
            if any(item.key == note['test'] for item in run.failed):
                raise CannotRun(f"{note['test']} keeps {len(todo)} test name(s) from running; {note['text']}; log {step}")
        for item in run.failed:
            item.evidence.append(tests.evidence('fails', 'the candidate', run.commit, run.log))
        taken_back, repaired = False, None
        try:
            isolate.find_causes(ci, candidate, run.failed, folder, base_text)
        except isolate.TakenBack:
            taken_back = True
        except isolate.Repaired as found:
            repaired = found
        # Never hidden: what fails without a request being the cause goes into the result, with the runs it was compared with.
        older = f'not from any request: it also fails on {base_text}'
        flaky = f'intermittent: failed on candidate {git.short(candidate.commit)} and passed there in an unchanged rerun'
        noted = [item for item in run.failed if item.verdict in ('older', 'intermittent')]
        notes += [_note(item.key, item.verdict, older if item.verdict == 'older' else flaky, item.evidence, item.excerpt) for item in noted]
        if taken_back:   # the caller sees it too, and tests what is left as a new candidate
            ci.log('  A request was taken back: the search ends, the others are tested without it')
            return Outcome([], notes, step)
        if repaired:
            return Outcome([], notes, step, repaired)
        if caused := [item for item in run.failed if item.verdict == 'request']:
            return Outcome(caused, notes, step)
        # Nobody's fault. The candidate still needs the tests that had no turn.
        known = {test for item in noted for test in item.tests}
        todo = [test for test in run.not_run if test not in known]
    return Outcome([], notes, step)


def _land_run(ci: Ci, requests: list[dict]) -> None:
    branch = requests[0]['branch']
    folder = _new_run(ci)
    active = [request for request in requests if request['branch'] == branch]
    _back_to_the_queue(ci, 'testing', why='its run ended without a word about it; tested again from the start')   # #585
    for request in active:
        store.set_state(ci, request['id'], 'testing', run=folder.name)
    ci.log(f"Run {folder.name}: requests {', '.join(request['id'] for request in active)} for {branch}")
    try:
        _LandRun(ci, branch, folder).work(active)
    except Exception as error:   # whatever it is, the runner goes on with the other requests
        _failed(ci, f'Run {folder.name}', [request['id'] for request in active], error, folder.name)


def _failed(ci: Ci, what: str, names: list[str], error: Exception, run: str) -> None:
    """A run that could not decide: its requests wait again when it goes away by itself, else somebody has to look."""
    later = isinstance(error, CannotRun) and error.later
    ci.log(f"{what}: {'back to waiting' if later else 'held'} - {error}" + ('' if isinstance(error, CannotRun) else f'\n{traceback.format_exc()}'))
    taken_in = [request['id'] for request in ci.requests('testing') if request['run'] == run]   # repairs that came later (#585)
    for name in dict.fromkeys([*names, *taken_in]):
        if ci.request(name)['state'] in ('testing', 'running'):
            store.set_state(ci, name, 'waiting' if later else 'held', f'{error} (run {run})', run)


class _LandRun:
    """Tests requests together until what is left is green."""

    def __init__(self, ci: Ci, branch: str, folder: RunFolder):
        self.ci, self.branch, self.folder = ci, branch, folder
        self.removed = False                # a request was taken out after tests had run
        self.earlier: list[dict] = []       # notes of the runs before
        self.repaired: list[str] = []       # what failed in this run until a waiting request repaired it

    def work(self, active: list[dict]) -> None:
        ci = self.ci
        while active := store.without_closed(ci, active):
            tip = git.tip(ci, self.branch)
            candidate = git.make_candidate(ci, tip.commit, active)
            self._sort_conflicts(tip, candidate)
            active = [step.request for step in candidate.steps]
            if not active:
                return
            git.run(ci, 'update-ref', f'refs/liberafx-ci/runs/{self.folder.name}', candidate.commit)
            new = candidate.commit != tip.commit
            # A file or an engine test in no feature selects nothing, so its tests would never run and nobody would notice.
            gaps = isolate.find_gaps(ci, candidate, self.folder.step('ownership'), tip.text) if new else []
            if refused := [gap for gap in gaps if gap.request]:
                self._refuse(tip, refused)
                active = self._still_testing(active)
                continue
            build.set_worktree(ci, candidate.commit, self.folder.path)
            selected = tests.select(ci, tip.commit, candidate.commit)['tests'] if new else []
            wanted = tests.joined(selected + [test for request in active for test in store.listed(request['tests'])])
            todo, left = kept.sort_out(ci, candidate.commit, wanted) if ci.config.retest == 'affected' else (wanted, [])
            if left:
                ci.log(f'  {len(left)} test name(s) kept from earlier candidates, {len(todo)} to run')
            outcome = _test_candidate(ci, candidate, todo, self.folder, tip.text)
            # Moved, or an earlier green candidate was taken apart: this one stands on something that will not land.
            if git.tip(ci, self.branch).commit != tip.commit:
                raise CannotRun(f'{self.branch} moved during the run', later=True)

            common = self._common(tip, wanted, left, outcome)
            check = [_note('Select-Tests --check', 'older', f'not from any request: {tip.text} has the same gap', gap.evidence, gap.excerpt) for gap in gaps]
            notes = outcome.notes + check
            notes += [note for note in self.earlier if note['test'] not in {own['test'] for own in notes}]
            if outcome.causes:
                out = [candidate.steps[index - 1] for index in sorted({item.high for item in outcome.causes})]
                for step in out:
                    self._take_out(step.request['id'], [item for item in outcome.causes if candidate.steps[item.high - 1] is step], common)
                self.removed, self.earlier = True, notes
                active = self._still_testing(active)
            elif outcome.repaired:
                self.earlier = notes
                self.repaired += outcome.repaired.told
                active = self._still_testing(active) + self._take_in(outcome.repaired)
            elif any(ci.taken_back(request['id']) for request in active):
                # Withdrawn while its candidate was tested: what is left was never tested without it.
                self.removed, self.earlier = True, notes
            else:
                landing.complete(ci, candidate, self.branch, self.folder.name, notes, common)
                return

    def _still_testing(self, active: list[dict]) -> list[dict]:
        return [request for request in active if self.ci.request(request['id'])['state'] == 'testing']

    def _take_in(self, repaired: isolate.Repaired) -> list[dict]:
        """The requests that are still waiting are tested from now on in this run."""
        taken = []
        with self.ci.locked():
            for request in repaired.requests:
                if self.ci.request(request['id'])['state'] == 'waiting':
                    store.set_state(self.ci, request['id'], 'testing', run=self.folder.name)
                    taken.append(request)
        self.ci.log(f"  Said to be repaired: {repaired}. No search; the next candidate has request(s) {', '.join(request['id'] for request in taken)} too")
        return taken

    def _sort_conflicts(self, tip: Tip, candidate: Candidate) -> None:
        for conflict in candidate.conflicts:
            name = conflict.request['id']
            if git.make_candidate(self.ci, tip.commit, [conflict.request]).conflicts:
                store.close_request(self.ci, name, 'conflict', f'it no longer applies to {tip.text}: {conflict.why}. Rebase and hand in again.')
            else:
                store.set_state(self.ci, name, 'waiting', f'together with a request before it: {conflict.why}; tried again after that one')

    def _common(self, tip: Tip, wanted: list[str], left: list[kept.Kept], outcome: Outcome) -> dict:
        """What the results of all requests of this run say."""
        common = {'run': self.folder.name, 'base': tip.text, 'logs': str(self.folder.path),
                  'tests': f"{len(wanted)} name(s)" + (f", see {outcome.log / 'tests.txt'}" if (outcome.log / 'tests.txt').is_file() else ', none of them new here')
                  if wanted else 'none: no suite covers these files'}
        if self.repaired:
            common['repaired'] = self.repaired
        if left:
            common['retest'] = 'affected - a pass on an earlier candidate counts where nothing between the two commits selects the test'
            common['kept'] = [dataclasses.asdict(entry) for entry in left]
        elif self.removed:
            common['retest'] = f'{self.ci.config.retest} - the whole selection of the remaining requests ran again'
        if (outcome.log / 'captures').is_dir():
            common['captures'] = str(outcome.log / 'captures')
        return common

    def _refuse(self, tip: Tip, gaps: list[isolate.Gap]) -> None:
        for gap in gaps:
            failure = {'test': 'Select-Tests --check', 'proof': gap.proof, 'guess': '', 'evidence': gap.evidence, 'excerpt': gap.excerpt}
            more = {'run': self.folder.name, 'base': tip.text, 'tests': 'none: refused before them', 'logs': str(self.folder.path), 'failures': [failure]}
            store.close_request(self.ci, gap.request, 'failed', f"Select-Tests --check fails because of it: {', '.join(gap.gaps[:4])}", more)

    def _take_out(self, request: str, items: list[Item], common: dict) -> None:
        failures = [{'test': item.key, 'proof': item.proof, 'guess': item.guess, 'evidence': item.evidence, 'excerpt': item.excerpt} for item in items]
        headline = f"{len(items)} test(s) fail because of it: {', '.join(item.key for item in items[:4])}"
        store.close_request(self.ci, request, 'failed', headline, {**common, 'failures': failures})


# --- Try runs and timings --------------------------------------------------------------------------------------------------
def _single(ci: Ci, request: dict) -> None:
    folder, name = _new_run(ci), request['id']
    store.set_state(ci, name, 'running', run=folder.name)
    ci.give_up = ci.file(name, 'cancel')
    try:
        (_try if request['kind'] == 'try' else _measure)(ci, request, folder)
    except Exception as error:   # as in _land_run
        _failed(ci, f'Request {name}', [name], error, folder.name)   # a withdrawn one goes back to waiting, where the loop closes it
    finally:
        ci.give_up = None


def _try(ci: Ci, request: dict, folder: RunFolder) -> None:
    name, wanted = request['id'], store.listed(request['tests'])
    commit, tested = (request['commit'], f"{git.short(request['commit'])} as handed in (--as-is)") if request.get('asIs') else git.for_trial(ci, request['commit'])
    ci.log(f'try run {name} tests {tested}')
    result = tests.run_tests(ci, commit, wanted, folder.step('try'), f'try run {name}')
    more: dict = {'run': folder.name, 'logs': str(result.log), 'tested': tested, 'testedCommit': commit}
    if (result.log / 'captures').is_dir():
        more['captures'] = str(result.log / 'captures')
    if result.failed:
        more['excerpt'] = [line for item in result.failed for line in item.excerpt]
        # Without fixtures no wanted test had its turn: that is not a failure of these tests, and the first line must say so.
        early = next((item for item in result.failed if item.key == 'suite:fixtures-regen' and item.key not in wanted), None)
        why = next((line for line in early.excerpt[1:] if 'FAILED' in line or 'error' in line), early.excerpt[0]) if early else ''
        headline = f'NOT TESTED, the fixtures could not be built or made: {why}' if early else ', '.join(item.key for item in result.failed)
        store.close_request(ci, name, 'failed', headline, more)
    else:
        again = ''.join(f' - INTERMITTENT, a fixture step passed only at the second attempt: {text}' for text in result.second_attempts)
        store.close_request(ci, name, 'passed', ', '.join(wanted) + again, more)


def _measure(ci: Ci, request: dict, folder: RunFolder) -> None:
    name, command, prepare = request['id'], request['command'], request['prepare']
    if isinstance(command, str):
        raise CannotRun('this timing was handed in as a PowerShell text, before the CI was Python: cancel it and hand it in again')
    step = folder.step('measure')
    step.mkdir()
    ci.activity(f"timing {name} ({git.short(request['commit'])})")
    ci.log(f"Timing {name} ({git.short(request['commit'])}), log {step}")
    build.set_worktree(ci, request['commit'], step)
    variables = {'LIBERAFX_CI_OUTPUT': str(step), 'LIBERAFX_CI_WORK': str(ci.work), 'LIBERAFX_CI_GODOT_BUILD': ci.config.godotBuildDir,
                 'LIBERAFX_CI_UNITY_PROJECT': ci.config.unityProject, 'LIBERAFX_CI_UNREAL_PROJECT': ci.config.unrealProject}
    lock = [sys.executable, str(TOOLS / 'Invoke-WithEngineLock.py')]
    code, log = 0, step / 'prepare.log'
    # The build runs before the lock, so it does not keep every other engine job waiting.
    if prepare:
        code = tests.run_program(ci, [shutil.which(prepare[0]) or prepare[0], *prepare[1:]], log, variables)
    if not code:
        log = step / 'measure.log'
        code = tests.run_program(ci, [*lock, '--engine', 'measure', '--purpose', f'local CI timing {name}', '--', *command], log, variables)
    lines = tests.tail(log, f'{log}.err', count=40)
    says = {0: 'measured alone, under the measure lock', quiet.NOT_STARTED: 'not measured: an engine ran outside every lock (its process is in the log)',
            quiet.DISTURBED: 'NOT QUIET: an engine ran outside every lock beside the measurement (its process is in the log); measure again'}
    store.close_request(ci, name, 'failed' if code else 'passed', says.get(code, f'the command ended with {code}'),
                        {'run': folder.name, 'logs': str(step), 'excerpt': lines})


# --- The loop --------------------------------------------------------------------------------------------------------------
def _back_to_the_queue(ci: Ci, *states: str, why: str) -> None:
    """Requests in these states that no run works on wait again. A written candidate has its own way to go on."""
    tested = {entry['id'] for candidate in git.green_candidates(ci) for entry in store.listed(candidate['requests'])}
    for request in ci.requests(*states):
        if request['id'] not in tested:
            ci.log(f"Request {request['id']} was in a run that did not end; it starts again")
            store.set_state(ci, request['id'], 'waiting', why)


def _restore(ci: Ci) -> None:
    """What an earlier runner left half done goes back to the queue. Only a written candidate file counts as tested."""
    child = (store.read_json(ci.root / 'runner.json') or {}).get('child')
    if child and store.is_process(child['pid'], child['started']):
        ci.log(f"Stopping process {child['pid']}, which the last runner left behind")
        tests.stop_program(child['pid'])
    for folder in (ci.root / 'requests').glob('new-*'):
        build.remove_folder(ci, folder)
    _back_to_the_queue(ci, 'testing', 'running', why='the runner stopped in the middle; tested again from the start')
    for candidate in git.green_candidates(ci):
        if any(ci.request(entry['id'])['state'] == 'testing' for entry in store.listed(candidate['requests'])):
            landing.publish(ci, candidate)


def _remove_old_runs(ci: Ci) -> None:
    keep = {candidate['run'] for candidate in git.green_candidates(ci)}   # a green candidate still needs its evidence
    for folder in sorted((ci.root / 'runs').iterdir(), reverse=True)[ci.config.keepRuns:]:
        if folder.name not in keep:
            build.remove_folder(ci, folder)


def own_files() -> str:
    """A key over the scripts the runner consists of."""
    parts = [COMMAND, TOOLS / 'Invoke-WithEngineLock.py', *sorted((TOOLS / 'liberatools').rglob('*.py'))]
    return hashlib.sha256(b'\0'.join(part.read_bytes() if part.is_file() else b'' for part in parts)).hexdigest()


def run(ci: Ci, once: bool = False) -> None:
    """Works until `stop`. once: until the queue is empty, without waiting for more requests. When a landing or somebody else
    changes the runner's own scripts, a new runner takes over between two runs: this process has the old ones in memory, and a
    script it still has to load would come from the new ones."""
    ci.patient = True
    (ci.root / 'stop').unlink(missing_ok=True)
    loaded = own_files()
    while _work(ci, once, loaded):
        ci.log("The CI's own scripts changed: a new runner takes over")
        if not (refusal := start(ci)):
            return
        loaded = own_files()
        ci.log(f'The new runner ended at once, so this one goes on with the old scripts until they change again:\n{refusal}')


def _work(ci: Ci, once: bool, loaded: str) -> bool:
    """One runner's life under the runner lock. True when the scripts are not those that are loaded any more."""
    with contextlib.ExitStack() as held:
        try:
            held.enter_context(store.open_alone(ci.root / 'runner.lock'))
        except OSError:
            raise ValueError(f'A runner is already working on {ci.root}.') from None
        _restore(ci)
        own = os.getpid()
        ci.runner = {'pid': own, 'started': store.started_text(own), 'activity': 'idle', 'since': store.now(), 'child': None, 'landing': []}
        held.callback(setattr, ci, 'runner', None)
        ci.activity('idle')
        ci.log(f'Runner started (process {own})')
        singles, hurry = 0, ci.root / 'now'   # singles: how many ran in a row
        while not tests.stop_wanted(ci):
            landing.land(ci)
            if not once and own_files() != loaded:
                return True
            waiting = store.without_closed(ci, ci.requests('waiting'))
            land = [request for request in waiting if request['kind'] == 'land']
            # A timing needs the whole machine for itself, so it starts only when no change waits for landing.
            single = [request for request in waiting if request['kind'] == 'try' or request['kind'] == 'measure' and not land]
            due = land and (once or hurry.exists() or store.age_minutes(land[0]['submitted']) >= ci.config.collectMinutes)
            if single and (not due or singles < ci.config.maxBetween):
                singles += 1
                _single(ci, single[0])
            elif due:
                singles = 0
                hurry.unlink(missing_ok=True)
                _land_run(ci, land)
            elif once:
                break
            else:
                time.sleep(ci.config.pollSeconds)
                continue
            _remove_old_runs(ci)
            ci.activity('idle')
        landing.land(ci)
        ci.log('Runner ended')
        return False


def start(ci: Ci) -> str:
    """Starts a runner of its own, hidden, that outlives this process and its console. Returns '' when it works, else what it said."""
    output = ci.root / 'runner-output.log'
    # Nothing of the caller's is handed on: a runner that keeps the caller's output open makes `start | tail` wait for ever.
    apart = processes.hidden_window() if processes.WINDOWS else {'start_new_session': True}
    with open(output, 'wb') as out, open(f'{output}.err', 'wb') as errors:
        process = subprocess.Popen([sys.executable, str(COMMAND), 'run', '--root', str(ci.root), '--repo', ci.git_dir],
                                   cwd=ci.root, stdin=subprocess.DEVNULL, stdout=out, stderr=errors, close_fds=True, **apart)
    for _ in range(100):
        state = store.runner_state(ci)
        if process.poll() is not None:
            return '\n'.join(tests.tail(output, f'{output}.err', count=8))
        if state['alive'] and state['pid'] != os.getpid():
            break
        time.sleep(0.2)
    return ''
