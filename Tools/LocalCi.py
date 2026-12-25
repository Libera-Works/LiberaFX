"""The local CI (#313): agents hand in commits, one runner tests them and moves the batch branch. Design: docs/design/local-ci.md.

For an agent, from its own worktree:
  python Tools/LocalCi.py submit --commit HEAD --batch batch/12 --tests godot:signal_value_smoke --by wt313 --note "what it does"
  python Tools/LocalCi.py wait --id 12              # exit 0 tested and green, 1 not, 2 --timeout-minutes is over, 3 no runner
  python Tools/LocalCi.py try --commit HEAD --tests godot:signal_value_smoke
  python Tools/LocalCi.py measure --commit HEAD --prepare cmake --build build --run python Tools/Measure.py 5
  python Tools/LocalCi.py status                    # or --id 12 for one request
  python Tools/LocalCi.py cancel --id 12

For the coordinator:
  python Tools/LocalCi.py prepare --unreal-source <project>.uproject   # once: the CI's own Unreal project
  python Tools/LocalCi.py start                     # the runner, hidden; run = in this window, run --once = until the queue is empty
  python Tools/LocalCi.py review --id 12 [--accept-notes]
  python Tools/LocalCi.py reject --id 12 --note "why"
  python Tools/LocalCi.py hold --id 12 --note "why"  # a waiting request stays out of the runs until its retry
  python Tools/LocalCi.py retry --id 12             # a held request
  python Tools/LocalCi.py now                       # do not wait for more requests
  python Tools/LocalCi.py stop [--now]              # after the current run; --now ends the current step

The tests that a change selects run anyway; --tests adds more. submit --repairs <test>: that test is red in a run that is going on, and
this change repairs it; the runner then takes the change into that run instead of searching for the cause. Names: liberatools/test_names.py. The commands of a timing are
argument lists, not a shell text: --prepare (a build, not timed) and --run come last, and everything after them belongs to them.
They find the CI's folders in LIBERAFX_CI_OUTPUT, _WORK, _GODOT_BUILD, _UNITY_PROJECT and _UNREAL_PROJECT.

The queue is in the folder --root (LIBERAFX_CI_ROOT, else localci in the test workspace), the same for every checkout."""
import argparse
import contextlib
import os
import sys
import threading
import time
from pathlib import Path

from liberatools import engine_run, paths
from liberatools.local_ci import build, git, isolate, landing, runner, store
from liberatools.local_ci.store import Ci
from liberatools.test_names import KIND_SUITES
from liberatools.test_selection import ENGINE_VERSION_SUITES

ME = 'python Tools/LocalCi.py'


class Refused(Exception):
    """What the caller is told, and the exit code."""

    def __init__(self, text: str, code: int = 1):
        super().__init__(text)
        self.code = code


@contextlib.contextmanager
def telling(ci: Ci):
    """Says every tellSeconds what the command does, so that nobody takes a slow one for a dead one."""
    ended, started = threading.Event(), time.monotonic()

    def tell() -> None:
        while not ended.wait(ci.config.tellSeconds):
            with contextlib.suppress(OSError):   # nobody reads any more; the command itself finds that out
                print(f"Still at work after {time.monotonic() - started:.0f} s: {ci.doing or 'reading the request'}.", flush=True)
    thread = threading.Thread(target=tell, daemon=True)
    thread.start()
    try:
        yield
    finally:
        ended.set()
        thread.join()


# --- Handing in ------------------------------------------------------------------------------------------------------------
def read_hand_in(ci: Ci, options: argparse.Namespace) -> tuple[str, list[str], list[str]]:
    """The commit, the wanted tests and those that it repairs, checked before anything is queued."""
    place = options.repo or paths.REPOSITORY
    commit = git.resolve(ci, options.commit, place)
    if not options.repo:
        # The script may be called from another checkout than its own, and HEAD is another commit there.
        here = git.line(ci, 'rev-parse', '--show-toplevel', at=os.getcwd(), check=False)
        there = here and git.resolve(ci, options.commit, here)
        if there and there != commit:
            raise Refused(f"'{options.commit}' is {git.short(commit) or 'nothing'} in {place}, where this script is, and {git.short(there)} in {here}, where you are. "
                          'Nothing was queued. Name the checkout with --repo, or the commit by its hash.')
    if not commit:
        raise Refused(f"There is no commit '{options.commit}' in {place}.")
    if dirty := git.run(ci, 'status', '--porcelain', at=place, check=False).lines:
        print(f'Note: {len(dirty)} uncommitted file(s) in {place} are not part of this.')
    whole_kinds = {f'suite:{suite}': f'{kind}:*' for kind, suite in KIND_SUITES.items()}
    repairs, names = ([name.strip() for text in texts for name in text.split(',') if name.strip()] for texts in (options.repairs, options.tests))
    for name in names + repairs:
        # One misspelt name would fail the whole collected run.
        if name.removeprefix('suite:') in ENGINE_VERSION_SUITES.values():
            raise Refused(f'{name} belongs to the pre-release run; the CI tests one version per engine.')
        if not git.test_exists(ci, commit, name):
            raise Refused(f"There is no test '{name}' in {git.short(commit)}. Names look like godot:signal_value_smoke, dotnet:--budget, suite:docs-links.")
    repairs = [whole_kinds.get(name, name) for name in repairs]
    # Whoever says that it repairs a test wants that test to run.
    return commit, list(dict.fromkeys([*(whole_kinds.get(name, name) for name in names), *repairs])), repairs


def add(ci: Ci, options: argparse.Namespace, kind: str, commit: str, **more) -> str:
    return store.add_request(ci, {'kind': kind, 'commit': commit, 'branch': '', 'tests': [], 'stackedOn': [], 'note': options.note, 'by': options.by, **more})


def submit(ci: Ci, options: argparse.Namespace) -> None:
    branch = options.batch
    if not git.may_land_on(ci, branch):
        raise Refused(f'The CI only lands on {ci.config.branchPattern}, not on {branch}.')
    if not git.resolve(ci, f'refs/heads/{branch}'):
        raise Refused(f'There is no branch {branch}.')
    commit, tests, repairs = read_hand_in(ci, options)
    # The replay takes a while, so the queue stays free meanwhile. The answer counts only for the queue it was found with: two hand-ins that
    # conflict with each other must not both see a free way.
    while True:
        seen, refusal, stacked, own = git.queue_view(ci, branch), None, [], []
        try:
            stacked, own = check_hand_in(ci, commit, branch)
        except Refused as refused:
            refusal = refused
        with ci.locked():
            if git.queue_view(ci, branch) == seen:
                if refusal:
                    raise refusal
                name = add(ci, options, 'land', commit, branch=branch, tests=tests, repairs=repairs, stackedOn=[below['id'] for below in stacked if below['state'] != 'landed'])
                break
        print('The queue changed meanwhile: looking again.', flush=True)
    print(f'Request {name}: {len(own)} commit(s) for {branch}' + (f", stacked on {', '.join(below['id'] for below in stacked)}" if stacked else '') + ':')
    for each in own:
        print('  ' + git.line(ci, 'log', '-1', '--format=%h %s', each))
    show_runner(ci)
    print(f'Wait for it in the background: {ME} wait --id {name}')


def check_hand_in(ci: Ci, commit: str, branch: str) -> tuple[list[dict], list[str]]:
    """The requests it is stacked on and its own commits; Refused when it cannot go into the queue as that is now."""
    head, stacked = git.resolve(ci, f'refs/heads/{branch}'), git.stacked_on(ci, commit, git.work_of(ci, branch))
    for below in stacked:
        if below['state'] == 'held':
            raise Refused(f"It is stacked on request {below['id']}, which is held. Hand it in when the coordinator has looked at that one.")
    own = git.own_commits(ci, commit, head, stacked)
    if not own:
        raise Refused(f'{git.short(commit)} brings nothing new: {branch} or an open request already has it.')
    if merge := git.line(ci, 'rev-list', '--min-parents=2', commit, f'^{head}', *(f"^{below['commit']}" for below in stacked)):
        base = next((below['commit'] for below in reversed(stacked) if below['state'] != 'landed'), head)
        raise Refused(f'The batch branch stays linear: rebase onto {git.short(base)} first (merge commit {git.short(merge)}).\n'
                      f'  git rebase {base} && git diff --stat {commit} HEAD\n'
                      'The second command prints nothing when the files are still those of the merged form.')
    refuse_conflicts(ci, {'id': '99999999', 'commit': commit, 'branch': branch}, stacked)
    return stacked, own


def refuse_conflicts(ci: Ci, new: dict, stacked: list[dict]) -> None:
    tip = git.tip(ci, new['branch'])

    def conflict(before: list[dict]) -> str:
        """Where the new request does not fit on top of these, '' when it does."""
        for found in git.make_candidate(ci, tip.commit, [*before, new]).conflicts:
            if found.request is new:
                return f'{found.why}. Nothing was queued.'
        return ''
    below_it = [below['id'] for below in stacked if below['state'] in ('waiting', 'testing')]
    if why := conflict([below for below in stacked if below['id'] in below_it]):
        raise Refused(f'CONFLICT with {tip.text}: {why} Rebase and hand in again.')
    before = [other for other in ci.requests('waiting', 'testing')
              if other['kind'] == 'land' and other['branch'] == new['branch'] and not ci.taken_back(other['id'])]
    if not conflict(before):
        refuse_problems(ci, tip, before, new)
        return
    # The first request it does not go with is the one to talk about. The ones it is stacked on are there from the start: without
    # them its own commits fit nowhere, and the first request of the queue would get the blame.
    for count, other in enumerate(before, 1):
        if other['id'] not in below_it and (why := conflict([each for place, each in enumerate(before) if place < count or each['id'] in below_it])):
            raise Refused(f"CONFLICT with waiting request {other['id']} ({other['by']} {other['note']}): {why} "
                          f"Stack this work on commit {git.short(other['commit'])}, or hand it in after that one has landed.")


def refuse_problems(ci: Ci, tip: git.Tip, before: list[dict], new: dict) -> None:
    """A landing refuses these too, but only when its run begins."""
    if not ci.config.checkHandIns:
        return
    last = git.make_candidate(ci, tip.commit, [*before, new]).steps[-1]   # known by now, so this costs little
    ci.doing = 'running Select-Tests --check on the queue with this change on top'
    if found := isolate.problems_at_submit(ci, last.before, last.commit):
        raise Refused('Select-Tests --check fails because of it. Nothing was queued.\n' + '\n'.join(f'  {line}' for line in found))


def try_run(ci: Ci, options: argparse.Namespace) -> None:
    commit, tests, _ = read_hand_in(ci, options)
    if not 1 <= len(tests) <= 3 or any(test.endswith(':*') for test in tests):
        raise Refused('A try run is one to three tests by name: --tests godot:<smoke>. Hand in the change to run more.')
    name = add(ci, options, 'try', commit, tests=tests, asIs=options.as_is)
    print(f"Try run {name}: {', '.join(tests)} on {git.short(commit)}{'' if options.as_is else ', put on the newest batch branch when it fits'}")
    show_runner(ci)


def measure(ci: Ci, options: argparse.Namespace) -> None:
    if not options.run:
        raise Refused('Give the command to time after --run; it runs in a checkout of the commit, with nothing else running.')
    commit, *_ = read_hand_in(ci, options)
    name = add(ci, options, 'measure', commit, command=options.run, prepare=options.prepare)
    print(f"Timing {name}: {' '.join(options.run)} on {git.short(commit)}")
    show_runner(ci)


# --- Looking ---------------------------------------------------------------------------------------------------------------
def show_runner(ci: Ci) -> None:
    state, waiting = store.runner_state(ci), ci.requests('waiting', 'testing', 'running')
    if state['alive']:
        print(f"Runner: alive (process {state['pid']}), {state['activity']}, for {store.age_minutes(state['since']):.0f} min")
        for line in store.listed(state.get('suites')):
            print(f'  {line}')
        for line in store.listed(state['landing']):
            print(f'Landing: {line}')
    elif waiting:
        print(f'*** NO RUNNER IS ALIVE and {len(waiting)} request(s) wait. Nothing is being tested. The coordinator starts it: {ME} start ***')
    else:
        print('Runner: not running (nothing waits)')


def wait(ci: Ci, options: argparse.Namespace) -> None:
    name = ci.named_request(options.id)['id']
    started = time.monotonic()
    alone, told = None, False   # since when no runner is alive, and whether that was said
    while True:
        request = ci.request(name)
        good = request['state'] in store.GOOD_STATES and (options.until, request['state']) != ('landed', 'green')
        if good or request['state'] not in store.OPEN_STATES:
            text = ci.file(name, 'result.txt').read_text(encoding='utf-8-sig')
            if good:
                print(text)
                return
            raise Refused(text)
        if request['state'] == 'held':
            raise Refused(f"Request {name}: HELD - {request['detail']}\nThe CI could not decide or could not run. The coordinator looks at it.")
        patience = ci.config.noRunnerMinutes
        if store.runner_state(ci)['alive']:
            alone, told = None, False
        elif alone is None:
            alone = time.monotonic()
        elif not told and time.monotonic() - alone >= min(60, patience * 30):   # a restart takes some seconds and is no news
            told = True
            print(f"NO RUNNER IS ALIVE: request {name} ({request['state']}) is not being worked on. Waiting {patience} more minutes for one.", flush=True)
        elif time.monotonic() - alone >= patience * 60:
            raise Refused(f'Request {name}: no runner for {patience} minutes. The request stays queued; tell the coordinator to run: {ME} start', 3)
        if options.timeout_minutes and time.monotonic() - started >= options.timeout_minutes * 60:
            raise Refused(f"Request {name}: still {request['state']} after {options.timeout_minutes} minutes. {request['detail']}", 2)
        time.sleep(ci.config.pollSeconds)


def status(ci: Ci, options: argparse.Namespace) -> None:
    if options.id:
        request = ci.named_request(options.id)
        print(f"Request {request['id']} [{request['kind']}]: {request['state']} - {request['detail']}")
        print(f"  commit {request['commit']} {request['branch']} by {request['by']}: {request['note']}")
        if tests := store.listed(request['tests']):
            print(f"  wanted: {', '.join(tests)}")
        if repairs := store.listed(request.get('repairs')):
            print(f"  repairs: {', '.join(repairs)}")
        if request['reviewed']:
            print('  reviewed')
        if ci.has(request['id'], 'result.txt'):
            print('\n' + ci.file(request['id'], 'result.txt').read_text(encoding='utf-8-sig'))
        return
    show_runner(ci)
    everything = ci.requests()
    closed = [request['id'] for request in everything if request['state'] not in store.OPEN_STATES][:-10]
    rows = [{'Id': request['id'], 'Kind': request['kind'], 'State': request['state'],
             'Read': '' if request['kind'] != 'land' else 'yes' if request['reviewed'] else 'no', 'Commit': git.short(request['commit']),
             'Branch': request['branch'], 'By': request['by'], 'Note': cut(request['note'], 60), 'Detail': cut(request['detail'], 80)}
            for request in everything if request['id'] not in closed]
    if rows:
        engine_run.print_table(rows)


def cut(text: str, length: int) -> str:
    return text if len(text) <= length else text[:length] + '...'


# --- The coordinator's answers ---------------------------------------------------------------------------------------------
def answer(ci: Ci, options: argparse.Namespace) -> None:
    """cancel, reject, review, hold and retry."""
    command = options.command
    with ci.locked():
        request = ci.named_request(options.id)
        name, state = request['id'], request['state']
        if state not in store.OPEN_STATES:
            raise Refused(f'Request {name} is already {state}.')
        if command in ('review', 'reject') and request['kind'] != 'land':
            raise Refused('Only a change for landing is reviewed.')
        who = options.by or 'coordinator'
        match command:
            case 'retry':
                if state != 'held':
                    raise Refused(f'Request {name} is {state}, not held.')
                store.set_state(ci, name, 'waiting', 'queued again')
            case 'hold':
                if state != 'waiting':
                    raise Refused(f'Request {name} is {state}, not waiting.')
                store.set_state(ci, name, 'held', f'held back by {who}' + (f': {options.note}' if options.note else ''))
            case 'cancel':
                store.write_text(ci.file(name, 'cancel'), store.now())
            case 'reject':
                if not options.note:
                    raise Refused('Say why with --note; the agent reads it.')
                store.write_json(ci.file(name, 'rejected.json'), {'by': who, 'at': store.now(), 'note': options.note})
            case 'review':
                accepted = accept_notes(ci, request) if options.accept_notes else ''
                store.write_json(ci.file(name, 'reviewed.json'), {'by': who, 'at': store.now(), 'acceptedNotes': accepted})
        # Nobody is working on these, so they end here. The runner takes care of one that is being tested or is green.
        idle = state in ('waiting', 'held') or state in ('testing', 'running') and not store.runner_state(ci)['alive']
        if idle and command in ('cancel', 'reject'):
            store.without_closed(ci, [request])
    print(f'Request {name}: {command} noted.')


def accept_notes(ci: Ci, request: dict) -> str:
    """The run whose failures from no request are accepted; they are shown."""
    candidate = next((found for found in git.green_candidates(ci) if found['run'] == request['run']), None)
    notes = store.listed(candidate['notes']) if candidate and request['state'] == 'green' else []
    if not notes:
        raise Refused(f"There is nothing to accept yet: request {request['id']} is {request['state']}" + (' without notes.' if request['state'] == 'green' else '.'))
    for note in notes:
        print(f"Accepted: {note['test']} - {note['text']}")
        for step in store.listed(note['evidence']):
            print(f"  {step['outcome']} on {step['on']} ({step['commit']})  {step['log']}")
    return request['run']


# --- The runner ------------------------------------------------------------------------------------------------------------
def start(ci: Ci, options: argparse.Namespace) -> None:
    if store.runner_state(ci)['alive']:
        print('The runner is already alive.')
    elif refusal := runner.start(ci):
        raise Refused(f'The runner ended at once: {refusal}')
    show_runner(ci)


def now(ci: Ci, options: argparse.Namespace) -> None:
    store.write_text(ci.root / 'now', store.now())
    print('The next collected run starts as soon as the runner is free.')


def stop(ci: Ci, options: argparse.Namespace) -> None:
    if not store.runner_state(ci)['alive']:
        print('No runner is alive.')
        return
    store.write_text(ci.root / 'stop', 'now' if options.now else 'after the current run')
    print(f"The runner stops {'now; what it was testing starts again next time' if options.now else 'after the current run'}.")


def read_options() -> argparse.Namespace:
    # What stands after --prepare and --run of a timing belongs to those commands, also what looks like an option of this script.
    words, timed = sys.argv[1:], {'prepare': [], 'run': []}
    if words[:1] == ['measure']:
        for name in ('run', 'prepare'):
            if f'--{name}' in words:
                cut_at = words.index(f'--{name}')
                words, timed[name] = words[:cut_at], words[cut_at + 1:]
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    everywhere = argparse.ArgumentParser(add_help=False)
    everywhere.add_argument('--root', type=Path, default=Path(os.environ.get('LIBERAFX_CI_ROOT') or paths.workspace_or_temp('localci', 'liberafx-localci')))
    everywhere.add_argument('--repo', type=Path, help='the checkout that --commit is read in; default: the one of this script')
    signed = argparse.ArgumentParser(add_help=False)
    signed.add_argument('--by', default='')
    signed.add_argument('--note', default='')
    hand_in = argparse.ArgumentParser(add_help=False, parents=[signed])
    hand_in.add_argument('--commit', required=True, help='a branch or HEAD is fine')
    hand_in.add_argument('--tests', nargs='+', default=[], help='comma separated')
    hand_in.set_defaults(repairs=[])
    commands = parser.add_subparsers(dest='command', required=True)

    def command(name: str, function, *parents: argparse.ArgumentParser, with_id: bool = False) -> argparse.ArgumentParser:
        added = commands.add_parser(name, parents=[everywhere, *parents])
        added.set_defaults(function=function)
        if with_id:
            added.add_argument('--id', required=True)
        return added
    submitting = command('submit', submit, hand_in)
    submitting.add_argument('--batch', required=True, help='the branch to land on, for example batch/12')
    submitting.add_argument('--repairs', nargs='+', default=[], help='tests that are red now and pass with this change; comma separated')
    command('try', try_run, hand_in).add_argument('--as-is', action='store_true', help='test exactly this commit, not its changes on the newest batch branch')
    command('measure', measure, hand_in).set_defaults(**timed)
    waiting = command('wait', wait, with_id=True)
    waiting.add_argument('--until', choices=['green', 'landed'], default='green')
    waiting.add_argument('--timeout-minutes', type=float, default=0)
    command('status', status).add_argument('--id', default='')
    for name in ('cancel', 'reject', 'hold', 'retry'):
        command(name, answer, signed, with_id=True)
    command('review', answer, signed, with_id=True).add_argument('--accept-notes', action='store_true')
    command('run', lambda ci, options: runner.run(ci, options.once)).add_argument('--once', action='store_true')
    command('start', start)
    command('now', now)
    command('stop', stop).add_argument('--now', action='store_true')
    command('prepare', lambda ci, options: print(f"The CI's Unreal project: {build.prepare_unreal(ci, options.unreal_source)}")) \
        .add_argument('--unreal-source', required=True, help='the Unreal test project to copy; Godot and Unity make their folders themselves')
    return parser.parse_args(words)


def nobody_reads() -> bool:
    """Whether the reader of our output has gone, as in `status | head -1`. Windows calls that an invalid argument."""
    try:
        sys.stdout.flush()   # what could not be written is still waiting
        return False
    except OSError:
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())   # the flush at the end must not fail either
        return True


def main() -> int:
    engine_run.open_output()
    options = read_options()
    try:
        ci = Ci(options.root, options.repo or paths.REPOSITORY)
        with telling(ci) if options.function in (submit, try_run, measure, answer) else contextlib.nullcontext():
            options.function(ci, options)
    except OSError:
        if not nobody_reads():
            raise
        return 141   # as a program that SIGPIPE ends
    except Refused as refusal:
        print(refusal)
        return refusal.code
    except ValueError as error:
        print(f'LocalCi: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
