"""Green candidates and how the batch branch moves to them. A candidate lands whole, in order, and only when every request in it is
reviewed and the branch has not moved since it was made."""
from . import git, store
from .git import Candidate
from .store import Ci

_OWN_FIELDS = ('id', 'kind', 'state', 'commit', 'branch', 'headline', 'finished')   # what write_result sets itself


def complete(ci: Ci, candidate: Candidate, branch: str, run: str, notes: list[dict], common: dict) -> None:
    """The candidate file makes a run count; the states after it only repeat what it says (runner.restore does so after a crash)."""
    entries = [{'id': step.request['id'], 'commit': step.request['commit'], 'landsAs': step.commit} for step in candidate.steps]
    green = {'run': run, 'status': 'green', 'branch': branch, 'base': candidate.base, 'commit': candidate.commit, 'finished': store.now(),
             'requests': entries, 'notes': notes, 'common': common}
    store.write_json(ci.root / 'candidates' / f'{run}.json', green)
    publish(ci, green)
    land(ci)


def publish(ci: Ci, candidate: dict) -> None:
    entries, notes = store.listed(candidate['requests']), store.listed(candidate['notes'])
    headline = f'tested together with {len(entries) - 1} other request(s)' + (f'; {len(notes)} failure(s) from no request, see below' if notes else '') \
        + f". It lands when every request of run {candidate['run']} is reviewed."
    for entry in entries:
        store.write_result(ci, entry['id'], 'green', headline, {**candidate['common'], 'notes': notes})
        store.set_state(ci, entry['id'], 'green', headline, candidate['run'])
        ci.log(f"Request {entry['id']}: green")


def _close(ci: Ci, candidate: dict, status: str) -> None:
    store.write_json(ci.root / 'candidates' / f"{candidate['run']}.json", {**candidate, 'status': status})
    git.run(ci, 'update-ref', '-d', f"refs/liberafx-ci/runs/{candidate['run']}", check=False)


def _gate(ci: Ci, candidate: dict) -> str:
    """Why a green candidate may not land yet, or ''."""
    reviews = {entry['id']: store.read_json(ci.file(entry['id'], 'reviewed.json')) for entry in store.listed(candidate['requests'])}
    if missing := [name for name, review in reviews.items() if not review]:
        return f"waits for the review of {', '.join(missing)}"
    # The acceptance names the run, so one given before these notes existed does not count.
    notes = store.listed(candidate['notes'])
    if notes and not any(review['acceptedNotes'] == candidate['run'] for review in reviews.values()):
        return f'has {len(notes)} failure(s) from no request: read them, then review --accept-notes'
    return ''


def land(ci: Ci) -> None:
    """Moves each batch branch as far as its reviewed candidates go, and takes apart those that cannot land any more."""
    messages: list[str] = []
    waits: set[str] = set()         # branches with a candidate that has to wait: later ones stand on it
    fallen: dict[str, set[str]] = {}   # branch -> the commits of candidates taken apart just now: what stands on them falls too
    for candidate in git.green_candidates(ci):
        branch, entries = candidate['branch'], store.listed(candidate['requests'])
        if branch in waits:
            continue
        head = git.resolve(ci, f'refs/heads/{branch}')
        # Already there: the runner died between moving the branch and writing it down.
        if not head or not git.is_ancestor(ci, candidate['commit'], head):
            back = [entry['id'] for entry in entries if ci.taken_back(entry['id'])]
            why = 'the candidate before it was taken apart' if candidate['base'] in fallen.get(branch, ()) else \
                f"request {', '.join(back)} was taken back" if back else f'{branch} moved' if head != candidate['base'] else ''
            if why:
                _take_apart(ci, candidate, why)
                fallen.setdefault(branch, set()).add(candidate['commit'])
                continue
            if refusal := _gate(ci, candidate) or git.move_branch(ci, branch, candidate['base'], candidate['commit']):
                messages.append(f"{branch}, run {candidate['run']}: {refusal}")
                waits.add(branch)
                continue
        for entry in entries:
            old = store.read_json(ci.file(entry['id'], 'result.json')) or {}
            more = {**{name: value for name, value in old.items() if name not in _OWN_FIELDS}, 'landed': entry['landsAs']}
            if entry['landsAs'] != entry['commit']:
                more['rebase'] = f"git rebase --onto {entry['landsAs']} {entry['commit']}"
            store.close_request(ci, entry['id'], 'landed', f"in {branch} as {git.short(entry['landsAs'])}" + _kept(candidate), more)
        _close(ci, candidate, 'landed')
    if ci.runner is not None and messages != ci.runner['landing']:
        ci.runner['landing'] = messages
        ci.activity()


def _kept(candidate: dict) -> str:
    count = len(store.listed(candidate['common'].get('kept')))
    return f'; {count} test name(s) were kept from earlier candidates, see the result' if count else ''


def _take_apart(ci: Ci, candidate: dict, why: str) -> None:
    ci.log(f"Candidate {candidate['run']} is taken apart: {why}")
    # Requests first: after a crash here the candidate is still green and is taken apart again.
    back = [entry['id'] for entry in store.listed(candidate['requests']) if ci.request(entry['id'])['state'] == 'green']
    for name in back:
        for file in ('result.json', 'result.txt'):
            ci.file(name, file).unlink(missing_ok=True)
        store.set_state(ci, name, 'waiting', f'tested again: {why}')
    _close(ci, candidate, 'apart')
    store.without_closed(ci, list(map(ci.request, back)))
