"""Git work. Commits are replayed with `git merge-tree` and written as objects, so nothing here needs a worktree: `submit` tries
exactly what the runner does later, also while the runner uses its worktree."""
import dataclasses
import fnmatch
import re
import subprocess
from pathlib import Path

from .. import engine_run, processes
from . import store
from .store import Ci


@dataclasses.dataclass
class Done:
    code: int
    out: bytes
    error: str

    @property
    def lines(self) -> list[str]:
        return [line for line in self.out.decode('utf-8', errors='replace').splitlines() if line]


def run(ci: Ci, *arguments: str, at: Path | str = '', check: bool = True, given: bytes = b'') -> Done:
    """at: a checkout; without it the command works on the repository alone."""
    place = ['-C', str(at)] if at else [f'--git-dir={ci.git_dir}']
    # git sets these in a hook; they would point every call at that checkout.
    clean = engine_run.environment({'GIT_DIR': None, 'GIT_WORK_TREE': None, 'GIT_INDEX_FILE': None})
    done = subprocess.run(['git', *place, *arguments], cwd=ci.root, input=given, capture_output=True, env=clean, **processes.hidden_window())
    error = done.stderr.decode('utf-8', errors='replace').strip()
    if done.returncode and check:
        raise RuntimeError(f"git {' '.join(arguments)} failed: {error}")
    return Done(done.returncode, done.stdout, error)


def line(ci: Ci, *arguments: str, **options) -> str:
    """The first line of the output, '' without any."""
    return next(iter(run(ci, *arguments, **options).lines), '')


def resolve(ci: Ci, name: str, at: Path | str = '') -> str:
    """The commit a name stands for, '' when there is none."""
    return line(ci, 'rev-parse', '--verify', '--quiet', f'{name}^{{commit}}', at=at, check=False)


def is_ancestor(ci: Ci, old: str, new: str) -> bool:
    return run(ci, 'merge-base', '--is-ancestor', old, new, check=False).code == 0


def short(commit: str) -> str:
    return commit[:9]


# --- Candidates ------------------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Conflict:
    request: dict
    commit: str         # the one that does not fit
    files: list[str]


@dataclasses.dataclass
class Step:
    """A request on top of those before it."""
    request: dict
    before: str
    commit: str


@dataclasses.dataclass
class Candidate:
    base: str
    commit: str
    steps: list[Step]
    conflicts: list[Conflict]

    @property
    def names(self) -> str:
        return ', '.join(step.request['id'] for step in self.steps)


def replay(ci: Ci, onto: str, commits: list[str]) -> tuple[str, str, list[str]]:
    """Puts commits on top of onto, one by one. Gives the last new commit and, at a conflict, the commit that does not fit and its
    files. A commit that already sits there keeps its hash; one whose change is already there is dropped. Author, date and message
    stay as they are, so the same input always gives the same hashes."""
    for commit in commits:
        parent = line(ci, 'rev-parse', f'{commit}^')
        if parent == onto:
            onto = commit
            continue
        merge = run(ci, 'merge-tree', '--write-tree', '--name-only', '--no-messages', f'--merge-base={parent}', onto, commit, check=False)
        if merge.code == 1:
            return onto, commit, list(dict.fromkeys(merge.lines[1:]))
        if merge.code:
            raise RuntimeError(f'git merge-tree failed for {commit}: {merge.error}')
        tree = merge.lines[0]
        if tree == line(ci, 'rev-parse', f'{onto}^{{tree}}'):
            continue
        # As bytes: a message may be in any encoding.
        header, gap, message = run(ci, 'cat-file', 'commit', commit).out.partition(b'\n\n')
        header = re.sub(rb'(?m)^tree [0-9a-f]+$', b'tree ' + tree.encode(), header)
        header = re.sub(rb'(?m)^parent [0-9a-f]+$', b'parent ' + onto.encode(), header)
        header = re.sub(rb'(?m)^gpgsig(-sha256)? .*(\n .*)*\n?', b'', header)   # the signature is one of the old commit
        onto = line(ci, 'hash-object', '-t', 'commit', '-w', '--stdin', given=header.rstrip(b'\n') + gap + message)
    return onto, '', []


def stacked_on(ci: Ci, commit: str, branch: str, request: str = '') -> list[dict]:
    """The requests whose commits this commit contains: open ones, and landed ones whose new commits are in the batch branch. One
    that was taken back does not count, so that its commits can be handed in again before the runner has closed it. request: the
    one that asks; later ones are not below it."""
    head, found = resolve(ci, f'refs/heads/{branch}'), []
    for other in ci.requests(*store.OPEN_STATES, 'landed'):
        if other['kind'] != 'land' or other['branch'] != branch or request and int(other['id']) >= int(request):
            continue
        if other['state'] == 'landed':
            landed = (store.read_json(ci.file(other['id'], 'result.json')) or {}).get('landed')
            if not landed or not is_ancestor(ci, landed, head):   # the branch was made anew, without it
                continue
        elif ci.taken_back(other['id']):
            continue
        if is_ancestor(ci, other['commit'], commit):
            found.append(other)
    return found


def own_commits(ci: Ci, commit: str, base: str, stacked: list[dict]) -> list[str]:
    """The commits a request brings itself: not in the batch branch, not in a request it is stacked on. Oldest first."""
    return run(ci, 'rev-list', '--reverse', '--topo-order', commit, f'^{base}', *(f"^{other['commit']}" for other in stacked)).lines


def make_candidate(ci: Ci, base: str, requests: list[dict]) -> Candidate:
    """The batch head with each request on top, in order, and those that do not fit."""
    candidate = Candidate(base, base, [], [])
    for request in requests:
        stacked = stacked_on(ci, request['commit'], request['branch'], request['id'])
        commit, refused, files = replay(ci, candidate.commit, own_commits(ci, request['commit'], base, stacked))
        if refused:
            candidate.conflicts.append(Conflict(request, refused, files))
            continue
        candidate.steps.append(Step(request, candidate.commit, commit))
        candidate.commit = commit
    return candidate


@dataclasses.dataclass
class Tip:
    commit: str
    text: str


def tip(ci: Ci, branch: str) -> Tip:
    """What the next candidate is built on: the newest green candidate that still leads to the batch head, else the head. One with
    a request that was taken back will be taken apart, so nothing is built on it."""
    head = resolve(ci, f'refs/heads/{branch}')
    if not head:
        raise RuntimeError(f'There is no branch {branch}.')
    found = Tip(head, f'batch head {short(head)}')
    for candidate in green_candidates(ci, branch):
        if candidate['base'] != found.commit or any(ci.taken_back(entry['id']) for entry in store.listed(candidate['requests'])):
            break
        found = Tip(candidate['commit'], f"green candidate {candidate['run']} on batch head {short(head)}")
    return found


def green_candidates(ci: Ci, branch: str = '') -> list[dict]:
    """Oldest first."""
    found = filter(None, map(store.read_json, sorted((ci.root / 'candidates').glob('*.json'))))
    return [candidate for candidate in found if candidate['status'] == 'green' and branch in ('', candidate['branch'])]


# --- Does a test exist in a commit? ----------------------------------------------------------------------------------------
def _has_text(ci: Ci, commit: str, text: str, *where: str) -> bool:
    return run(ci, 'grep', '-q', '-F', '-e', text, commit, '--', *where, check=False).code == 0


def test_exists(ci: Ci, commit: str, test: str) -> bool:
    """A test that a request adds does not exist before it, and cannot fail there."""
    kind, _, name = test.partition(':')
    if name == '*':
        return True
    if kind == 'suite':
        text = run(ci, 'show', f'{commit}:Tools/test-impact.json', check=False).out.decode('utf-8', errors='replace')
        return re.search(rf'"{re.escape(name)}"\s*:\s*\{{', text) is not None
    match kind:
        case 'godot':
            return _has_text(ci, commit, f'"{name}":', 'Runtime/Integrations/Godot/Tests/smokes.json')
        case 'unity':
            return _has_text(ci, commit, f'"{name}":', 'Runtime/Integrations/Unity/Editor/Tests/verifications.json')
        case 'dotnet':
            return _has_text(ci, commit, f'"{name}"', 'Tests/Program.cs')
        case 'ctest':
            found = _has_text(ci, commit, name, 'Runtime/tests/cmake')
        case 'unreal':   # a path may name a group of tests
            found = _has_text(ci, commit, f'"{name}', 'Runtime/Integrations/Unreal')
        case _:
            return False
    # Names that a loop makes are written out only in the feature graph.
    return found or _has_text(ci, commit, f'"{name}"', 'Tools/test-features.json')


# --- Moving the batch branch -----------------------------------------------------------------------------------------------
def may_land_on(ci: Ci, branch: str) -> bool:
    return fnmatch.fnmatchcase(branch, ci.config.branchPattern) and branch not in ('main', 'master')


def move_branch(ci: Ci, branch: str, old: str, new: str) -> str:
    """Moves the batch branch forward to a tested commit. Returns '' when done, else why not (the runner tries again later)."""
    if not may_land_on(ci, branch):
        return f'the runner may not move {branch} (only {ci.config.branchPattern})'
    if not is_ancestor(ci, old, new):
        return f'{new} is not a fast-forward of {old}'
    ref = f'refs/heads/{branch}'
    # A rebase detaches its worktree but still owns the branch: the end of the rebase would undo a move.
    for folder in (Path(ci.git_dir), *Path(ci.git_dir, 'worktrees').glob('*')):
        for name in (folder / 'rebase-merge/head-name', folder / 'rebase-apply/head-name'):
            if name.is_file() and name.read_text(encoding='utf-8').strip() == ref:
                return f'a rebase of {branch} is in progress ({folder})'
    worktree = folder = ''
    for text in run(ci, 'worktree', 'list', '--porcelain').lines:
        if text.startswith('worktree '):
            folder = text[9:]
        elif text == f'branch {ref}':
            worktree = folder
    if resolve(ci, ref) != old:
        return f'{branch} moved'
    if not worktree:
        return f'{branch} moved' if run(ci, 'update-ref', '-m', 'local CI: tested and reviewed', ref, new, old, check=False).code else ''
    # merge --ff-only brings the files and the index of that worktree along, and refuses over local changes.
    merge = run(ci, '-c', 'merge.autoStash=false', 'merge', '--ff-only', '--quiet', new, at=worktree, check=False)
    return f"the worktree {worktree} does not let {branch} move: {' '.join(merge.error.split())[:600]}" if merge.code else ''
