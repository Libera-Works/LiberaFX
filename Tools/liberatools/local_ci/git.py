"""Git work. Commits are replayed with `git merge-tree` and written as objects, so nothing here needs a worktree: `submit` tries
exactly what the runner does later, also while the runner uses its worktree."""
import contextlib
import dataclasses
import fnmatch
import functools
import hashlib
import io
import json
import re
import subprocess
import sys
import tarfile
import tempfile
import time
from collections.abc import Iterable
from pathlib import Path

from .. import engine_run, native_tests, processes, unity_groups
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


def run(ci: Ci, *arguments: str, at: Path | str = '', check: bool = True, given: bytes = b'', index: Path | None = None) -> Done:
    """at: a checkout; without it the command works on the repository alone, with index as its index file."""
    place = ['-C', str(at)] if at else [f'--git-dir={ci.git_dir}']
    # git sets these in a hook; they would point every call at that checkout.
    clean = engine_run.environment({'GIT_DIR': None, 'GIT_WORK_TREE': None, 'GIT_INDEX_FILE': str(index) if index else None})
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


@functools.lru_cache(maxsize=64)
def history(ci: Ci, commit: str) -> frozenset[str]:
    """A commit (its full hash) and all before it, which never changes. For many questions about one commit: is_ancestor starts
    git for each."""
    return frozenset(run(ci, 'rev-list', commit).lines)


def short(commit: str) -> str:
    return commit[:9]


# --- Candidates ------------------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Conflict:
    request: dict
    commit: str         # the one that does not fit
    files: list[str]
    text: str = ''      # what else is wrong with it, when no file conflicts

    @property
    def why(self) -> str:
        return f'commit {short(self.commit)}' + (f': {self.text}' if self.text else f" conflicts in {', '.join(self.files[:8])}")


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
    stay as they are, so the same input always gives the same hashes. A conflict in generated pages alone leaves them as they were;
    regenerate() writes them."""
    for commit in commits:
        parent, tree_before = run(ci, 'rev-parse', f'{commit}^', f'{onto}^{{tree}}').lines
        if parent == onto:
            onto = commit
            continue
        merge = run(ci, 'merge-tree', '--write-tree', '--name-only', '--no-messages', f'--merge-base={parent}', onto, commit, check=False)
        if merge.code not in (0, 1):
            raise RuntimeError(f'git merge-tree failed for {commit}: {merge.error}')
        tree = merge.lines[0]
        if merge.code == 1:
            files = list(dict.fromkeys(merge.lines[1:]))
            pages = {path: object_id(ci, onto, path) for page in GENERATED if object_id(ci, tree, page.script) for path in page.paths}
            if not all(pages.get(file) for file in files):
                return onto, commit, files
            tree = with_files(ci, tree, {file: pages[file] for file in files})
        if tree == tree_before:
            continue
        onto = rewritten(ci, commit, tree, onto)
    return onto, '', []


def rewritten(ci: Ci, commit: str, tree: str, parent: str) -> str:
    """The commit with other files on another parent."""
    # As bytes: a message may be in any encoding.
    header, gap, message = run(ci, 'cat-file', 'commit', commit).out.partition(b'\n\n')
    header = re.sub(rb'(?m)^tree [0-9a-f]+$', b'tree ' + tree.encode(), header)
    header = re.sub(rb'(?m)^parent [0-9a-f]+$', b'parent ' + parent.encode(), header)
    header = re.sub(rb'(?m)^gpgsig(-sha256)? .*(\n .*)*\n?', b'', header)   # the signature is one of the old commit
    return line(ci, 'hash-object', '-t', 'commit', '-w', '--stdin', given=header.rstrip(b'\n') + gap + message)


# --- Generated pages -------------------------------------------------------------------------------------------------------
@dataclasses.dataclass(frozen=True)
class Pages:
    """Committed files that one run of a script writes from others. Two requests that both change them never conflict for that."""
    paths: tuple[str, ...]
    script: str
    sources: tuple[str, ...]   # all that the script reads, other scripts too
    arguments: tuple[str, ...] = ()


GENERATED = (
    Pages(('docs/design/feature-graph.md',), 'Tools/Write-FeatureGraph.py', ('Tools/test-features.json', 'Tools/liberatools/questions.py', 'Tools/liberatools/native_tests.py',
                                                                                        'Core/tests/cmake', 'Editor/Assets/Translations')),
    Pages(('docs/site/node-reference.md', 'docs/site/ja/node-reference.md'), 'Tools/Generate-NodeReference.py',
          ('Tools/Write-NodeAvailability.py', 'Tools/liberatools/doc_links.py', 'Editor/Assets/Nodes', 'Editor/Assets/Enums', 'Editor/Assets/Modules/manifest.json',
           'Editor/Assets/Translations'), ('docs/site',)),
)
GENERATOR_SECONDS = 60
_written: dict[tuple[str, ...], dict[str, str]] = {}   # what the same script made of the same sources


def object_id(ci: Ci, tree: str, path: str) -> str:
    """'' when the tree or commit does not have it."""
    return line(ci, 'rev-parse', '--verify', '--quiet', f'{tree}:{path}', check=False)


def object_ids(ci: Ci, tree: str, paths: tuple[str, ...]) -> dict[str, str]:
    """Of the files and folders that the tree or commit has."""
    entries = (text.split('\t', 1) for text in run(ci, 'ls-tree', '--full-tree', tree, '--', *paths).lines)
    found = {path: about.split()[2] for about, path in entries}
    return {path: found[path] for path in paths if path in found}


def with_files(ci: Ci, tree: str, blobs: dict[str, str]) -> str:
    """The tree with other contents at these paths."""
    with tempfile.TemporaryDirectory(prefix='index-', dir=ci.root) as folder:
        index = Path(folder, 'index')
        run(ci, 'read-tree', tree, index=index)
        for path, blob in blobs.items():
            run(ci, 'update-index', '--add', '--cacheinfo', f'100644,{blob},{path}', index=index)
        return line(ci, 'write-tree', index=index)


def regenerate(ci: Ci, before: str, commit: str) -> tuple[str, str]:
    """The last commit of a request (it starts after before) with its generated pages as their scripts write them now, so that
    what is tested is what lands. The second value says why a script cannot."""
    for page in GENERATED:
        if commit == before or not object_id(ci, commit, page.script) or \
                not run(ci, 'diff-tree', '-r', '--quiet', before, commit, '--', *page.paths, page.script, *page.sources, check=False).code:
            continue
        blobs, error = _write(ci, commit, page)
        if error:
            return commit, f"{page.script} cannot write {', '.join(page.paths)}: {error}"
        if blobs != object_ids(ci, commit, page.paths):
            commit = rewritten(ci, commit, with_files(ci, commit, blobs), line(ci, 'rev-parse', f'{commit}^'))
    return commit, ''


def extract(ci: Ci, commit: str, paths: Iterable[str], folder: Path) -> None:
    """Those files and folders of a commit, which must have them, without a checkout."""
    with tarfile.open(fileobj=io.BytesIO(run(ci, 'archive', '--format=tar', commit, '--', *paths).out)) as archive:
        archive.extractall(folder, filter='data')


def _write(ci: Ci, commit: str, page: Pages) -> tuple[dict[str, str], str]:
    """Runs the commit's own script on the commit's own sources, in a folder with nothing else: the blob of each page
    it wrote, or its error."""
    inputs = object_ids(ci, commit, (page.script, *page.sources))
    key = (page.script, *(f'{path} {found}' for path, found in inputs.items()))
    if key in _written:
        return _written[key], ''
    with tempfile.TemporaryDirectory(prefix='generated-', dir=ci.root, ignore_cleanup_errors=True) as name:
        folder = Path(name).resolve()
        extract(ci, commit, inputs, folder)
        for path in page.paths:
            (folder / path).parent.mkdir(parents=True, exist_ok=True)
        clean = engine_run.environment({'GIT_DIR': None, 'GIT_WORK_TREE': None, 'GIT_INDEX_FILE': None, 'PYTHONIOENCODING': 'utf-8'})
        try:
            done = subprocess.run([sys.executable, '-B', str(folder / page.script), *page.arguments], cwd=folder, stdin=subprocess.DEVNULL,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=clean, timeout=GENERATOR_SECONDS, **processes.hidden_window())
        except subprocess.TimeoutExpired:
            return {}, f'it did not end in {GENERATOR_SECONDS} s'
        if done.returncode:
            text = ' | '.join(done.stdout.decode('utf-8', errors='replace').split('\n')[-12:])
            return {}, f"it ended with {done.returncode}: {' '.join(text.split())[-800:]}"
        if missing := [path for path in page.paths if not (folder / path).is_file()]:
            return {}, f"it ended with 0 and did not write {', '.join(missing)}"
        blobs = {path: line(ci, 'hash-object', '-w', '--stdin', given=(folder / path).read_bytes().replace(b'\r\n', b'\n')) for path in page.paths}
    _written[key] = blobs
    return blobs, ''


def work_of(ci: Ci, branch: str) -> list[dict]:
    """The requests that others can be stacked on: open ones, and landed ones whose new commits are in the batch branch. One that was
    taken back does not count, so that its commits can be handed in again before the runner has closed it."""
    head, found = resolve(ci, f'refs/heads/{branch}'), []
    for other in ci.requests(*store.OPEN_STATES, 'landed'):
        if other['kind'] != 'land' or other['branch'] != branch:
            continue
        if other['state'] == 'landed':
            landed = (store.read_json(ci.file(other['id'], 'result.json')) or {}).get('landed')
            if landed not in history(ci, head):   # the branch was made anew, without it
                continue
        elif ci.taken_back(other['id']):
            continue
        found.append(other)
    return found


def stacked_on(ci: Ci, commit: str, work: list[dict], request: str = '') -> list[dict]:
    """Those of work_of() whose commits this commit contains. request: the one that asks; later ones are not below it."""
    return [other for other in work if not (request and int(other['id']) >= int(request)) and other['commit'] in history(ci, commit)]


def own_commits(ci: Ci, commit: str, base: str, stacked: list[dict]) -> list[str]:
    """The commits a request brings itself: not in the batch branch, not in a request it is stacked on. Oldest first."""
    return run(ci, 'rev-list', '--reverse', '--topo-order', commit, f'^{base}', *(f"^{other['commit']}" for other in stacked)).lines


# What a request gives on top of a commit depends on nothing but the commits and this file, so each such step is written down: the next
# hand-in replays only what is new in the queue, and so does the runner.
STORE = 'replayed'
STORE_SECONDS = 24 * 3600   # git keeps commits that nothing names for two weeks
_RULES = hashlib.sha256(Path(__file__).read_bytes() + sys.version.encode()).hexdigest()


def put_on(ci: Ci, onto: str, commits: list[str], again: bool = False) -> tuple[str, str, list[str], str]:
    """replay() and regenerate(): the new commit, the commit that does not fit and its files, and what a script said. again: do not
    believe what is written down."""
    file = ci.root / STORE / f"{hashlib.sha256(json.dumps([_RULES, onto, commits]).encode()).hexdigest()}.json"
    if not again and (known := store.read_json(file)) and time.time() - known['at'] < STORE_SECONDS:
        return known['commit'], known['refused'], known['files'], ''
    commit, refused, files = replay(ci, onto, commits)
    if not refused:
        commit, text = regenerate(ci, onto, commit)
        if text:   # perhaps only this time: the script may have been too slow
            return commit, '', [], text
    file.parent.mkdir(exist_ok=True)
    for old in file.parent.iterdir():
        with contextlib.suppress(OSError):   # another command removes it, too
            if time.time() - old.stat().st_mtime > STORE_SECONDS:
                old.unlink()
    store.write_json(file, {'commit': commit, 'refused': refused, 'files': files, 'at': time.time()})
    return commit, refused, files, ''


def make_candidate(ci: Ci, base: str, requests: list[dict], again: bool = False) -> Candidate:
    """The batch head with each request on top, in order, and those that do not fit."""
    candidate, work = Candidate(base, base, [], []), {branch: work_of(ci, branch) for branch in {request['branch'] for request in requests}}
    try:
        for count, request in enumerate(requests, 1):
            ci.doing = f"putting request {count} of {len(requests)} on top of those before it"
            stacked = stacked_on(ci, request['commit'], work[request['branch']], request['id'])
            commit, refused, files, text = put_on(ci, candidate.commit, own_commits(ci, request['commit'], base, stacked), again)
            if refused or text:
                candidate.conflicts.append(Conflict(request, refused or request['commit'], files, text))
                continue
            candidate.steps.append(Step(request, candidate.commit, commit))
            candidate.commit = commit
        lost = not resolve(ci, candidate.commit)
    except RuntimeError:
        if again or all(resolve(ci, step.commit) for step in candidate.steps):
            raise
        lost = True
    # Somebody cleaned the repository by hand, and a commit that was written down is gone.
    return make_candidate(ci, base, requests, True) if lost and not again else candidate


def for_trial(ci: Ci, commit: str) -> tuple[str, str]:
    """The commit that a try run tests, and what to say of it: the commits of its branch on the newest batch branch, as a landing puts
    them (#430). So little differs from what the CI built last, and the answer holds for the batch. As it was handed in when that
    does not go: nobody can repair a conflict here."""
    names = run(ci, 'for-each-ref', '--sort=-version:refname', '--format=%(refname:short)', 'refs/heads').lines
    branch = next((name for name in names if may_land_on(ci, name)), '')
    if not branch:
        return commit, f'{short(commit)} as handed in: there is no batch branch'
    head = resolve(ci, f'refs/heads/{branch}')
    where = f'{branch} ({short(head)})'
    # What is below it and has landed is in the branch, perhaps with other hashes. What has not landed is tested with it.
    landed = [other for other in stacked_on(ci, commit, work_of(ci, branch)) if other['state'] == 'landed']
    own = own_commits(ci, commit, head, landed)
    if not own:
        return commit, f'{short(commit)} as handed in: it has nothing that is not in {where}'
    onto, refused, files, said = put_on(ci, head, own)
    if refused or said:
        why = f"{short(refused)} conflicts in {', '.join(files[:4])}" if refused else said
        return commit, f'{short(commit)} as handed in, NOT on {where}: {why}'
    return onto, f"{short(onto)}, that is {len(own)} commit(s) up to {short(commit)} on {where}"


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


def queue_view(ci: Ci, branch: str) -> tuple:
    """All that decides whether a hand-in fits: the same again means the same answer. Whether a request is tested just now or was
    reviewed does not count."""
    requests = [(request['id'], 'waiting' if request['state'] == 'testing' else request['state'], ci.taken_back(request['id']))
                for request in ci.requests(*store.OPEN_STATES, 'landed') if request['kind'] == 'land' and request['branch'] == branch]
    return resolve(ci, f'refs/heads/{branch}'), tip(ci, branch), requests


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
            return _has_text(ci, commit, f'"{name}":', 'Plugins/Godot/Tests/smokes.json')
        case 'unity':
            return all(_has_text(ci, commit, f'"{part}":', 'Plugins/Unity/Editor/Tests/verifications.json') for part in unity_groups.split_sequence(name))
        case 'dotnet':
            return _has_text(ci, commit, f'"{name}"', 'Tests/Program.cs')
        case 'ctest':
            return name in _native_tests(ci, commit)
        case 'unreal':   # a path may name a group of tests
            found = _has_text(ci, commit, f'"{name}', 'Plugins/Unreal')
        case _:
            return False
    # A name that the test's code puts together is written out only in the feature graph.
    return found or _has_text(ci, commit, f'"{name}"', 'Tools/test-features.json')


_LISTS = {'godot': ('Plugins/Godot/Tests/smokes.json', 'smokes'), 'unity': ('Plugins/Unity/Editor/Tests/verifications.json', 'verifications')}
_IN_CODE = {'dotnet': (r'"(--[a-z0-9-]+)"', 'Tests/Program.cs'), 'unreal': (r'"(Libera\.[A-Za-z0-9_.]+)"', 'Plugins/Unreal')}


def _native_tests(ci: Ci, commit: str) -> list[str]:
    """Those that the commit registers, with the names that a loop makes."""
    lines = run(ci, 'grep', '-h', '-e', '', commit, '--', native_tests.FOLDER + '/*.cmake', check=False).out.decode('utf-8', errors='replace')
    return native_tests.registered(lines.replace('\r\n', '\n'))


def _test_names(ci: Ci, commit: str) -> set[str]:
    found = {f'ctest:{name}' for name in _native_tests(ci, commit)}
    for kind, (file, key) in _LISTS.items():
        text = run(ci, 'show', f'{commit}:{file}', check=False).out.decode('utf-8-sig')
        found |= {f'{kind}:{name}' for name in (json.loads(text)[key] if text else ())}
    for kind, (pattern, where) in _IN_CODE.items():
        text = run(ci, 'grep', '-h', '-E', '-e', pattern, commit, '--', where, check=False).out.decode('utf-8', errors='replace')
        found |= {f'{kind}:{name}' for name in re.findall(pattern, text)}
    return found


def new_tests(ci: Ci, before: str, after: str) -> list[str]:
    """The tests that only the second commit has, also under a new name (#541)."""
    return sorted(_test_names(ci, after) - _test_names(ci, before))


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
