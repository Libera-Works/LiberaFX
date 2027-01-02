"""Which suites and tests a change needs (Tools/Select-Tests.py explains the rules), from two data files:
Tools/test-impact.json maps paths to suites, Tools/test-features.json (the feature graph) narrows the tests inside them."""
import collections
import dataclasses
import importlib.util
import json
import re
import subprocess
from collections.abc import Iterable
from pathlib import Path

from . import fixture_use, native_tests, program_switches, test_names
from .core_wrappers import sources_of
from .fixture_use import UNREAL_TEST
from .paths import REPOSITORY
from .questions import SHARED_PLAYERS, question_count, with_questions, wrong_questions
from .test_names import KIND_SUITES

# #246: the suites of the other supported engine versions. Each follows its everyday suite (same reasons, same tests) and
# runs only when its engine is asked for.
ENGINE_VERSION_SUITES = {'unreal': 'unreal-5.8', 'unreal-ship': 'unreal-ship-clean', 'unity': 'unity-7'}
REQUIRED_BY = 'required by'
READS_FIXTURE = 'reads the fixtures written with it'
# #315: the main logic of every script is Python, for all systems.
SYSTEM_SCRIPT = re.compile(r'\.(ps1|psm1|psd1|sh|bash|zsh|bat|cmd|vbs)', re.IGNORECASE)
SYSTEM_SCRIPT_NOTE = '(a script for one system; write it in Python)'
NO_RULE_NOTE = '(no rule in Tools/test-impact.json: a change of it runs every suite of every engine)'
GAP_NOTES = (SYSTEM_SCRIPT_NOTE, NO_RULE_NOTE)   # a line of --check without one names a file in no feature
CHECK_SCRIPT = re.compile(r'Tools/[\w-]+\.py')
READS = re.compile(r'^def reads\(', re.MULTILINE)
TRANSLATION = re.compile(r'Editor/Assets/Translations/([A-Za-z0-9]+)\.[A-Za-z-]+\.json')


class Globs:
    """** spans folders, * stays inside one folder, ? is one character; whole path, upper and lower case alike."""

    def __init__(self, globs: list[str] | None):
        pieces = {'**/': '(?:.*/)?', '**': '.*', '*': '[^/]*', '?': '[^/]'}
        # One pattern for all: the feature graph has thousands of globs, and --check asks each of them about thousands of files.
        self.pattern = re.compile('|'.join(''.join(pieces.get(part) or re.escape(part) for part in re.split(r'(\*\*/|\*\*|\*|\?)', glob))
                                           for glob in globs), re.IGNORECASE) if globs else None

    def match(self, path: str) -> bool:
        return bool(self.pattern and self.pattern.fullmatch(path))


def unique(items: Iterable[str]) -> list[str]:
    return list(dict.fromkeys(items))


def git_lines(repository: Path, *arguments: str) -> list[str] | None:
    """None when git refused."""
    done = subprocess.run(['git', '-C', str(repository), *arguments], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
    return done.stdout.decode('utf-8', errors='replace').replace('\r\n', '\n').split('\n') if done.returncode == 0 else None


def git_paths(repository: Path, *arguments: str) -> list[str] | None:
    lines = git_lines(repository, *arguments)
    return None if lines is None else [line for line in lines if line]


def owners_in(features: dict[str, Globs], path: str) -> list[str]:
    """The features whose globs take a path. A file through which Unreal compiles a Core source belongs where that source does
    (#647): the map does not name it."""
    return [name for name, globs in features.items() if any(globs.match(one) for one in sources_of(path) or [path])]


# --- The two data files ----------------------------------------------------------------------------------------------
def load_script(script: str):
    """A script of this repository as a module; its main does not run."""
    spec = importlib.util.spec_from_file_location(re.sub(r'\W', '_', script), REPOSITORY / script)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ImpactMap:
    def __init__(self, path: Path):
        data = json.loads(path.read_text(encoding='utf-8-sig'))
        self.tiers, self.setup, self.suites, self.groups = data['tiers'], data.get('setup', {}), data['suites'], data.get('groups', {})
        self.rules = [(rule['name'], Globs(rule['globs']), Globs(rule.get('exclude')), self.expand(rule['suites'])) for rule in data['rules']]
        # The steps say which scripts a suite checks with. A change of such a script runs its suite, and so does one of what its
        # reads() names (the generators that search the code).
        self.checks = [(suite, script) for suite, about in self.suites.items() for script in check_scripts(about)]
        self.readers = [(suite, script, Globs(load_script(script).reads())) for suite, script in self.checks
                        if (REPOSITORY / script).is_file() and READS.search((REPOSITORY / script).read_text(encoding='utf-8-sig'))]
        self.fixtures = fixture_use.FixtureUse(REPOSITORY)

    def knows(self, path: str) -> bool:
        """Does a rule or a step say which suites the path needs?"""
        return any(path == script for _, script in self.checks) or any(globs.match(path) and not exclude.match(path) for _, globs, exclude, _ in self.rules)

    def expand(self, names: list[str]) -> list[str]:
        found = []
        for name in names:
            if name not in self.groups and name not in self.suites:
                raise ValueError(f"test-impact.json: unknown {'group' if name.startswith('@') else 'suite'} {name}")
            found += self.expand(self.groups[name]) if name in self.groups else [name]
        return found


def check_scripts(suite: dict) -> list[str]:
    """The scripts of a suite's steps that only check, `{python} Tools/<script>.py [--check]`: they take nothing of a run."""
    words = [step.get('run', []) for step in suite.get('steps', [])]
    return [run[1] for run in words if run[:1] == ['{python}'] and run[2:] in ([], ['--check']) and CHECK_SCRIPT.fullmatch(run[1])]


def setup_order(setup: dict[str, dict], names: list[str]) -> list[str]:
    """These parts of the setup, each after those it requires."""
    return unique([part for name in names for part in [*setup_order(setup, setup[name].get('requires', [])), name]])


@dataclasses.dataclass
class UiTests:
    tests: list[str]
    reason: str
    driven: bool     # False: no test really drives this view, these are the closest
    feature: str


class FeatureGraph:
    def __init__(self, path: Path):
        written = path.read_text(encoding='utf-8-sig')
        self.written = json.loads(written)
        self.data = native_tests.with_native_tests(with_questions(json.loads(written)), REPOSITORY / native_tests.FOLDER)
        self.features = {feature['id']: feature for feature in self.data['features']}
        self.paths = {name: Globs(feature.get('paths')) for name, feature in self.features.items()}
        self.layers = {name: Globs(self.data['layers'].get(name)) for name in ('tests', 'ui', 'editor', 'compiler', 'runtime')}
        self.views = [(Globs(view['paths']), view) for view in self.data['views']]
        self.shared_styles, self.shared_tests = Globs(self.data['sharedStyles']['paths']), self.data['sharedStyles']['tests']
        self.reads = [(Globs(entry['paths']), entry['test']) for entry in self.data.get('reads', [])]
        self.at_landing = set(self.data.get('atLanding', {}).get('tests', []))
        self.required, self.everything = (Globs(self.data['ownership'][name]) for name in ('required', 'everything'))

    def tests(self, feature: str, kind: str) -> list[str]:
        return (self.features[feature].get('tests') or {}).get(kind) or []

    def smoke(self, feature: str, kind: str) -> list[str]:
        return (self.features[feature].get('smoke') or {}).get(kind) or []

    def ui(self, feature: str) -> list[str]:
        return self.features[feature].get('ui') or []

    def dotnet_switches(self) -> set[str]:
        """Every .NET switch that a feature or the shared styles list."""
        return {*self.shared_tests, *(name for feature in self.features for name in (*self.tests(feature, 'dotnet'), *self.ui(feature)))}

    def layer(self, path: str) -> str:
        """tests, ui, editor, compiler, runtime or other: the first three narrow the selection, the rest spread fully."""
        return next((name for name, globs in self.layers.items() if globs.match(path)), 'other')

    @staticmethod
    def translation(path: str) -> str:
        match = TRANSLATION.fullmatch(path)
        return match[1] if match else ''

    def owners(self, path: str) -> list[str]:
        """The features that own a path: matching feature paths, and the feature of a translation prefix."""
        prefix = self.data['translations'].get(self.translation(path))
        return unique(owners_in(self.paths, path) + ([prefix] if prefix else []))

    def shared_by_all(self, path: str) -> bool:
        """A file of ownership.everything: in no feature, and a change of it runs the tests of all."""
        return any(self.everything.match(name) for name in sources_of(path) or [path])

    def ui_tests(self, path: str) -> UiTests | None:
        """The UI tests of a ui-layer path: shared styles, then the per-view map, then the owning features' ui tests (smoke
        tests when a feature has no ui test). None when nothing owns the path."""
        if self.shared_styles.match(path):
            return UiTests(self.shared_tests, 'shared style (a few representative UI suites)', True, 'shared')
        owners = self.owners(path)
        owned = ', '.join(owners)
        for globs, view in self.views:
            if globs.match(path):
                return UiTests(view['tests'], 'view map', view.get('driven') is not False, owned)
        prefix = self.translation(path)
        tag = f'translation {prefix} -> ' if prefix else ''
        if tests := unique(name for owner in owners for name in self.ui(owner)):
            return UiTests(tests, f'{tag}{owned} UI tests', True, owned)
        if tests := unique(name for owner in owners for name in self.smoke(owner, 'dotnet')):
            return UiTests(tests, f'{tag}{owned} smoke tests (no UI test)', False, owned)
        return None

    def reach(self, seeds: list[str]) -> dict[str, str]:
        """Every feature that depends on the seeds, directly or through others -> the one it was reached through."""
        dependents = collections.defaultdict(list)
        for name, feature in self.features.items():
            for dependency in feature.get('dependsOn') or []:
                dependents[dependency].append(name)
        via: dict[str, str] = {}
        queue = collections.deque(seeds)
        while queue:
            current = queue.popleft()
            for name in dependents[current]:
                if name not in via and name not in seeds:
                    via[name] = current
                    queue.append(name)
        return via


def narrowed_files(graph: FeatureGraph, tracked: list[str]) -> list[str]:
    """The files of ownership.everything that a feature owns too, one line for each entry: _select_tests asks for owners first,
    so such a file runs the tests of its owners only. "narrows": {"<file>": "<why>"} in the feature says that it is meant."""
    given = {(name, path): why for name, feature in graph.features.items() for path, why in (feature.get('narrows') or {}).items()}
    found = [(name, path) for path in tracked if graph.shared_by_all(path) for name in graph.owners(path)]
    return [f'{path}: owned by {name}' for name, path in found if not given.get((name, path), '').strip()] + \
        [f'{path}: {name} gives a reason, but does not take it out' for name, path in given if (name, path) not in found]


def check_ownership(repository: Path, graph: FeatureGraph, impact: ImpactMap | None = None) -> tuple[bool, list[str]]:
    """--check: every test and every file of the required areas belongs to a feature, a rule says which suites every tracked
    file needs, and every script is Python. Returns the lines to print."""
    # A test in no feature never runs and nobody notices (#305): a feature lists it, or "unassigned" says why not.
    # The other way round, a name whose test is gone looks like a test that runs (#602).
    unlisted, gone = [], []
    for kind, file, key in (('godot', 'Plugins/Godot/Tests/smokes.json', 'smokes'),
                            ('unity', 'Plugins/Unity/Editor/Tests/verifications.json', 'verifications')):
        listed = {name for feature in graph.features for name in graph.tests(feature, kind)}
        listed |= {entry['name'] for entry in graph.data['unassigned'] if entry['kind'] == kind}
        entries = json.loads((repository / file).read_text(encoding='utf-8-sig'))[key]
        unlisted += [f'{kind} {name}' for name in entries if name not in listed]
        gone += [f'{kind} {name}' for name in sorted(listed) if name not in entries]
    tracked = git_paths(repository, 'ls-files')
    if not tracked:
        return False, [f'FAIL: git lists no files in {repository}']
    unreal = {name for path in tracked if re.search(r'^Plugins/Unreal/.*\.(cpp|inl|h)$', path) and (repository / path).is_file()
              for name in UNREAL_TEST.findall((repository / path).read_text(encoding='utf-8-sig', errors='replace'))}
    # What a full .NET run plays (run-dotnet-suites.py). Fixture writers and tools are no tests, their names say it.
    program = fixture_use.texts(repository, program_switches.PROGRAM).get(program_switches.PROGRAM, '')
    excused = {entry['name'] for entry in graph.data['unassigned'] if entry['kind'] == 'dotnet'}
    unlisted += [f'dotnet {name}' for name in sorted(program_switches.every_suite(program_switches.named_switches(program)) - graph.dotnet_switches() - excused)]
    listed = {name for feature in graph.features for name in graph.tests(feature, 'unreal')}
    excused = {entry['name'] for entry in graph.data['unassigned'] if entry['kind'] == 'unreal'}
    unlisted += [f'unreal {test}' for test in sorted(unreal) if not any(test == name or test.startswith(name + '.') for name in listed | excused)]
    gone += [f'unreal {name}' for name in sorted(listed) if not any(test == name or test.startswith(name + '.') for test in unreal)]
    orphans = [path for path in tracked if graph.required.match(path) and not graph.shared_by_all(path) and not graph.shared_styles.match(path)
               and not any(globs.match(path) for globs, _ in graph.views) and not graph.owners(path)]
    views = [path for path in tracked if re.search(r'^Editor/Views/.*\.(cs|axaml)$', path)]
    untested = [path for path in views if not (found := graph.ui_tests(path)) or not found.driven]
    lines = [f'Ownership check: {len(tracked)} tracked files, {len(views)} view files.']
    if untested:
        stems = unique(re.sub(r'(\.[A-Za-z0-9]+)*\.(axaml\.cs|axaml|cs)$', '', path) for path in untested)
        lines.append(f"Views no UI test drives ({len(stems)} views; the closest tests are selected): {', '.join(stems)}")
    # All of it at once: the local CI compares the lists of two commits to find the request that brought a gap.
    if unlisted:
        lines.append(f'FAIL: {len(unlisted)} test(s) in no feature of Tools/test-features.json and not under unassigned: ' + ', '.join(unlisted))
    # A change of a shared Core file runs the smoke tests of every feature (#649): without one, a feature is passed by in silence.
    if smokeless := [name for name in graph.features if graph.tests(name, 'dotnet') and not graph.smoke(name, 'dotnet')]:
        lines.append(f'FAIL: {len(smokeless)} feature(s) of Tools/test-features.json have .NET tests and no .NET smoke test: ' + ', '.join(smokeless))
    lines.append(question_count(graph.written))
    questions = wrong_questions(graph.written, {file.stem for file in (repository / 'Tests/Engines').glob('*.py')})
    if questions:
        lines += [f'FAIL: {len(questions)} question(s) of Tools/test-features.json to the engines are not complete:', *(f'  {line}' for line in questions)]
    if gone:
        lines.append(f'FAIL: {len(gone)} test(s) that Tools/test-features.json names do not exist: ' + ', '.join(gone))
    if orphans:
        lines += [f'FAIL: {len(orphans)} file(s) belong to no feature in Tools/test-features.json; add them to a feature '
                       '(or a translation prefix):', *(f'  {path}' for path in orphans)]
    if narrowed := narrowed_files(graph, tracked):
        lines += [f'FAIL: {len(narrowed)} time(s) a feature in Tools/test-features.json takes a file out of the ones that run every test '
                  '(ownership.everything): an owner\'s tests run instead of all. Leave the file out of the feature, or give the reason '
                  'in the feature\'s "narrows":', *(f'  {line}' for line in narrowed)]
    wrappers = [path for place in (*graph.written['features'], {'paths': graph.written['ownership']['everything']}) for path in place.get('paths') or [] if sources_of(path)]
    if wrappers:
        lines += [f'FAIL: Tools/test-features.json names {len(wrappers)} file(s) through which Unreal compiles a Core source. They belong where that source does; take them out:',
                  *(f'  {path}' for path in wrappers)]
    # The fail safe of a change is every suite of every engine: right for a file nobody knows yet, far too much once it is tracked.
    impact = impact or ImpactMap(repository / 'Tools/test-impact.json')
    if unmapped := [path for path in tracked if not impact.knows(path)]:
        lines += [f'FAIL: {len(unmapped)} file(s) match no rule in Tools/test-impact.json; add them to one:', *(f'  {path} {NO_RULE_NOTE}' for path in unmapped)]
    scripts = [path for path in tracked if SYSTEM_SCRIPT.fullmatch(Path(path).suffix)]
    if scripts:
        lines += [f'FAIL: {len(scripts)} script(s) run on one system only (.agents/skills/liberafx-local-test-suites, "Scripts are Python"):',
                  *(f'  {path} {SYSTEM_SCRIPT_NOTE}' for path in scripts)]
    if unlisted or gone or smokeless or questions or orphans or narrowed or wrappers or unmapped or scripts:
        return False, lines
    return True, [*lines, 'OK: every file in the required areas belongs to a feature, every tracked file has a rule, and every script is Python.']


# --- One selection ---------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Request:
    base: str = 'origin/main'
    head: str = 'HEAD'
    uncommitted: bool = True
    everything: bool = False
    paths: list[str] | None = None
    named: test_names.Named | None = None
    engines: tuple[str, ...] = ('Unreal', 'Godot', 'Unity')
    before_main: bool = False
    only_suites: list[str] = dataclasses.field(default_factory=list)
    former: dict[str, list[str]] | None = None   # deleted files -> who owned them; None: read from the base


@dataclasses.dataclass
class Why:
    files: list[str] = dataclasses.field(default_factory=list)
    tests: dict[str, set[str]] = dataclasses.field(default_factory=dict)   # kind -> names


class Selection:
    def __init__(self, repository: Path, impact: ImpactMap, graph: FeatureGraph, request: Request):
        self.repository, self.impact, self.graph, self.request = repository, impact, graph, request
        self.source = ''
        self.fail_safe = ''                                  # why everything is selected
        self.unmapped: list[str] = []                        # changed paths no rule matches
        self.reasons: dict[str, dict[str, list[str]]] = {}   # suite -> why -> changed paths (REQUIRED_BY: the requiring suites)
        self.path_suites: dict[str, set[str]] = {}           # changed path -> the suites its rules select
        self.scope: dict[str, list[str]] = {}                # kind -> its tests; a missing kind runs every test
        self.why: dict[str, Why] = {}                        # the reason per test
        self.hits: dict[str, list[str]] = {}                 # changed feature -> its changed paths
        self.hit_layers: dict[str, set[str]] = {}            # ... in which layers: full, editor, ui
        self.downstream: list[str] = []                      # the features that depend on them
        self.notes: list[str] = []
        self.unassigned: list[str] = []
        self.no_ui_test: list[str] = []
        self.changed = self._changed_paths()
        self.former = self._former_owners()
        self.at_landing: list[str] = []                      # .NET tests left to the landing run, which plays everything
        self._blocks: list[tuple[set[str], str]] | None = None   # of Tests/Program.cs: its tests, its text
        self.layers = {path: graph.layer(path) for path in self.changed}
        self._select_suites()
        self.filtered = [suite for suite in self.reasons if impact.suites[suite].get('engine') not in (None, *request.engines)]
        for suite in self.filtered:   # before the required suites, so a filtered engine does not pull in its fixtures
            del self.reasons[suite]
        self.required_by = self._require()
        self._update()
        if self.changed and not self.fail_safe:
            self._select_tests()
        if request.named:   # exactly the named tests; a kind given as * stays out of the scope
            self.scope = {kind: names for kind, names in request.named.tests.items() if test_names.EVERY not in names}
        # A suite asked for by its own name runs whole, whatever single tests of its kind stand beside it.
        self.whole = {*ENGINE_VERSION_SUITES.values(), 'native-fixture-ctest'} & set(request.named.suites if request.named else ())
        self.plain_ctests, self.fixture_ctests = self._split_ctests()
        if request.only_suites:   # the named suites and nothing else (also how the parallel runs start one child per suite)
            for suite in request.only_suites:
                self._add_reason(suite, '--only-suite')
            self.selected = [suite for suite in impact.suites if suite in request.only_suites]
            self.direct = set(self.selected)

    def _update(self) -> None:
        self.selected = [suite for suite in self.impact.suites if suite in self.reasons]
        self.direct = {suite for suite in self.selected if set(self.reasons[suite]) - {REQUIRED_BY}}

    def _add_reason(self, suite: str, why: str, *items: str) -> None:
        known = self.reasons.setdefault(suite, {}).setdefault(why, [])
        known += [item for item in items if item not in known]

    # --- The changed paths -------------------------------------------------------------------------------------------
    def _changed_paths(self) -> list[str]:
        request = self.request
        if request.everything:
            return []
        if request.paths:
            self.source = 'paths given with --paths'
            return sorted({path.strip().replace('\\', '/').removeprefix('./') for path in request.paths})
        if request.named:
            return []
        self.source = f"git diff {request.base}...{request.head}{' + uncommitted + untracked' if request.uncommitted else ''}"
        if git_lines(self.repository, 'rev-parse', '--verify', '--quiet', request.base + '^{commit}') is None:
            self.fail_safe = f"base ref '{request.base}' was not found"
            return []
        # --no-renames lists both the old and the new path of a moved file.
        queries = [('diff', '--name-only', '--no-renames', f'{request.base}...{request.head}')]
        if request.uncommitted:
            queries += [('diff', '--name-only', '--no-renames', 'HEAD'), ('ls-files', '--others', '--exclude-standard')]
        lists = [git_paths(self.repository, *query) for query in queries]
        if None in lists:
            self.fail_safe = 'a git query failed'
        return sorted({path for paths in lists for path in paths or []})

    # --- Suites ------------------------------------------------------------------------------------------------------
    def _select_suites(self) -> None:
        if self.request.everything or self.fail_safe:
            for suite in self.impact.suites:
                self._add_reason(suite, '--all' if self.request.everything else f'fail safe: {self.fail_safe}')
        elif self.request.named:
            for suite in self.request.named.suites:
                if suite not in self.impact.suites:
                    raise ValueError(f"--tests: unknown suite '{suite}'.")
                self._add_reason(suite, 'requested with --tests')
        else:
            for path in self.changed:
                self._select_suites_of(path)
        # #255: the native tests that read compiler fixtures (label fixture) run in native-fixture-ctest, after fixtures-regen
        # with the fixture root, whenever native-ctest is selected; native-ctest leaves them out (-LE fixture).
        for leader, follower in {**ENGINE_VERSION_SUITES, 'native-ctest': 'native-fixture-ctest'}.items():
            if leader in self.reasons and follower in self.impact.suites:
                for why, items in self.reasons[leader].items():
                    self._add_reason(follower, why, *items)
        # Too slow for every run: only the run before a merge to main has them, or who names them.
        for suite in (name for name, about in self.impact.suites.items() if about.get('beforeMain')):
            if self.request.before_main:
                self._add_reason(suite, '--before-main')
            elif not self.request.named:
                self.reasons.pop(suite, None)

    def _select_suites_of(self, path: str) -> None:
        rules = [(name, suites) for name, globs, exclude, suites in self.impact.rules if globs.match(path) and not exclude.match(path)]
        self.path_suites[path] = {suite for _, suites in rules for suite in suites}
        for name, suites in rules:
            for suite in suites:
                self._add_reason(suite, f'{name} [{self.layers[path]}]', path)
        for suite, script in self.impact.checks:
            if path == script:
                self.path_suites[path].add(suite)
                self._add_reason(suite, f'a step of {suite}', path)
        for suite, script, globs in self.impact.readers:
            if globs.match(path):
                self.path_suites[path].add(suite)
                self._add_reason(suite, f'read by {script}', path)
        if places := self.impact.fixtures.places(path):
            self._add_reason('fixtures-regen', 'writes compiler fixtures', path)
            for kind in self._fixture_readers(places):
                self._add_reason(KIND_SUITES[kind], READS_FIXTURE, path)
        if not self.impact.knows(path):
            self.unmapped.append(path)
            self.path_suites[path] = set(self.impact.suites)
            for suite in self.impact.suites:
                self._add_reason(suite, 'unmapped path (fail safe)', path)

    def _former_owners(self) -> dict[str, list[str]]:
        """Deleted files -> the features that owned them (#649): the map of today no longer names them, and a file in no feature
        runs every test. Read from the map at the base, so there is none with --paths."""
        request = self.request
        if request.former is not None:
            return request.former
        gone = [path for path in self.changed if not (self.repository / path).exists()]
        if request.paths or not gone:
            return {}
        fork = git_lines(self.repository, 'merge-base', request.base, request.head)
        written = git_lines(self.repository, 'show', f'{fork[0]}:Tools/test-features.json') if fork else None
        try:
            features = json.loads('\n'.join(written or []).removeprefix('\ufeff'))['features']
        except (ValueError, KeyError):
            return {}
        before = {feature['id']: Globs(feature.get('paths')) for feature in features if feature['id'] in self.graph.features}
        return {path: owners for path in gone if (owners := owners_in(before, path))}

    def _owners(self, path: str) -> list[str]:
        return self.graph.owners(path) or ([] if self.graph.shared_by_all(path) else self.former.get(path, []))

    def _suites_of_class(self, path: str) -> set[str]:
        """The switches whose block in Tests/Program.cs calls a class of this test file, whatever feature owns the file."""
        file = self.repository / path
        if not path.endswith('.cs') or path == program_switches.PROGRAM or not file.is_file():
            return set()
        if self._blocks is None:
            lines = (self.repository / program_switches.PROGRAM).read_text(encoding='utf-8-sig').split('\n')
            self._blocks = [(block.tests, '\n'.join(lines[block.start - 1:block.end]))
                            for block in program_switches.read_blocks(lines, self.graph.dotnet_switches()) or []]
        classes = '|'.join(re.findall(r'^[\w ]*\bclass (\w+)', file.read_text(encoding='utf-8-sig'), re.MULTILINE))
        called = re.compile(rf'\b(?:{classes})\.') if classes else None
        return {test for tests, text in self._blocks if called and called.search(text) for test in tests}

    def _fixture_readers(self, places: set[str]) -> dict[str, list[str]]:
        """Kind -> the tests that read these places, without those of an engine that no feature has (measurements)."""
        found = {}
        for kind, tests in self.impact.fixtures.read_by(places).items():
            listed = {name for feature in self.graph.features for name in self.graph.tests(feature, kind)}
            if tests := [test for test in tests if kind == 'ctest' or any(test == name or kind == 'unreal' and test.startswith(name + '.') for name in listed)]:
                found[kind] = tests
        return found

    def _require(self) -> dict[str, list[str]]:
        required_by: dict[str, list[str]] = {}
        queue = collections.deque(self.reasons)
        while queue:
            suite = queue.popleft()
            for needed in self.impact.suites[suite].get('requires', []):
                required_by.setdefault(needed, []).append(suite)
                if needed not in self.reasons:
                    queue.append(needed)
                self._add_reason(needed, REQUIRED_BY, suite)
        return required_by

    # --- Tests -------------------------------------------------------------------------------------------------------
    def _add_why(self, reason: str, file: str, kind: str, names: Iterable[str]) -> None:
        if not names:
            return
        why = self.why.setdefault(reason, Why())
        if file and file not in why.files:
            why.files.append(file)
        why.tests.setdefault(kind, set()).update(names)

    def _program_switches(self) -> set[str] | None:
        """The .NET switches of the changed blocks of Tests/Program.cs; None (every .NET test) when it changed elsewhere, its
        layout cannot be read, or there is no diff to read (--paths)."""
        request, program = self.request, program_switches.PROGRAM
        if request.paths or program not in self.changed:
            return None
        known = self.graph.dotnet_switches()

        def changed(revision: str, lines: list[str] | None) -> set[str] | None:
            diff = git_lines(self.repository, 'diff', '-U0', '--no-renames', revision, '--', program)
            return None if diff is None or lines is None else program_switches.changed_switches(diff, lines, known)
        switches = changed(f'{request.base}...{request.head}', git_lines(self.repository, 'show', f'{request.head}:{program}'))
        if switches is None or not request.uncommitted:
            return switches
        file = self.repository / program
        more = changed('HEAD', file.read_text(encoding='utf-8-sig').split('\n') if file.is_file() else None)
        return None if more is None else switches | more

    def _select_ui_tests(self, path: str, owners: list[str]) -> None:
        if found := self.graph.ui_tests(path):
            if not found.driven:
                self.no_ui_test.append(f'{path} ({found.feature})')
            self._add_why(f'[ui] {found.reason}', path, 'dotnet', found.tests)
        elif owners:
            self.no_ui_test.append(f"{path} ({', '.join(owners)})")
            self._add_why('[ui] shared-style suites (the view has no test)', path, 'dotnet', self.graph.shared_tests)
        else:
            if not self.graph.shared_by_all(path):
                self.unassigned.append(path)
            self._add_why('[ui] file in no feature: shared-style suites', path, 'dotnet', self.graph.shared_tests)

    def _select_tests(self) -> None:
        """For each kind, the tests the changed files need. The layer of a file decides how far it spreads."""
        graph, switches = self.graph, self._program_switches()
        every: set[str] = set()                         # the kinds that run every test
        asked: set[str] = set()                         # tests of atLanding whose own code changed
        full: list[str] = []                            # changed features whose dependents run their smoke tests of every kind,
        editor: list[str] = []                          # and those whose dependents run only the .NET ones
        for path, layer in self.layers.items():
            owners = self._owners(path)
            for owner in owners:
                self.hits.setdefault(owner, []).append(path)
                self.hit_layers.setdefault(owner, set()).add(layer if layer in ('ui', 'editor', 'tests') else 'full')
            places = self.impact.fixtures.places(path)
            for kind, names in self._fixture_readers(places).items():
                self._add_why(f"[fixtures] tests that read {', '.join(sorted(places))}", path, kind, names)
            if 'dotnet-smoke' in self.path_suites[path]:
                for globs, test in graph.reads:
                    if globs.match(path):
                        self._add_why(f'[reads] {test} checks these files itself', path, 'dotnet', [test])
            if layer == 'ui':
                self._select_ui_tests(path, owners)
            elif layer == 'editor' and owners:
                editor += owners
                for owner in owners:
                    self._add_why(f'[editor] {owner} (.NET tests)', path, 'dotnet', graph.tests(owner, 'dotnet'))
            elif owners:
                called = self._suites_of_class(path) if layer == 'tests' else set()
                self._add_why('[tests] the switches that call the changed class', path, 'dotnet', called)
                if layer == 'tests':
                    asked |= called or {test for owner in owners for test in graph.tests(owner, 'dotnet')}
                # No code of the product reads a test, so nothing that depends on the owner can break by it (#649). Only when no
                # .NET test is found that would run the file does it spread like any other.
                if layer != 'tests' or not (called or any(graph.tests(owner, 'dotnet') for owner in owners)):
                    full += owners
                for owner in owners:
                    for kind in KIND_SUITES:
                        self._add_why(f'[{layer}] {owner} (all tests)', path, kind, graph.tests(owner, kind))
            elif path == program_switches.PROGRAM and switches is not None:
                self._add_why('[switch] Tests/Program.cs: the switches of the changed blocks', path, 'dotnet', switches)
                if not switches:
                    self.notes.append('Tests/Program.cs: the changed blocks are fixture writers or were removed whole; no .NET test '
                                      'lists them (fixtures-regen still runs)')
            else:
                self._select_every_test(path, layer, every)
        reach_full, reach_editor = graph.reach(unique(full)), graph.reach(unique(full + editor))
        self.downstream = [name for name in reach_editor if name not in self.hits]
        # A suite that runs only for its fixtures: the features that depend on this one do not see a changed fixture.
        fixtures_only = {kind for kind, suite in KIND_SUITES.items() if set(self.reasons.get(suite, ())) == {READS_FIXTURE}}
        for name in graph.features:
            hit = self.hit_layers.get(name, set())
            for kind in KIND_SUITES:
                if kind in fixtures_only:
                    continue
                reach = reach_editor if kind == 'dotnet' else reach_full
                if name in reach and 'full' not in hit and not (kind == 'dotnet' and 'editor' in hit):
                    layer = 'full' if name in reach_full else 'editor'
                    self._add_why(f'[{layer}] smoke of {name} (depends on {reach[name]})', '', kind, graph.smoke(name, kind))
        if not self.request.before_main and 'dotnet' not in every:
            held = graph.at_landing - asked
            self.at_landing = sorted({name for why in self.why.values() for name in why.tests.get('dotnet', ())} & held)
            for why in self.why.values():
                why.tests = {kind: names - held if kind == 'dotnet' else names for kind, names in why.tests.items()}
            if self.at_landing:
                self.notes.append(f"left to the landing run (atLanding): {', '.join(self.at_landing)}")
        self.scope = {kind: sorted({name for why in self.why.values() for name in why.tests.get(kind, ())})
                      for kind in KIND_SUITES if kind not in every}

    def _select_every_test(self, path: str, layer: str, every: set[str]) -> None:
        """A path outside every feature runs every test of the kinds it selects."""
        shared = self.graph.shared_by_all(path)
        # .NET reaches Core only through the native library (#649): the smoke tests of every feature see a fault in it, and
        # "reads" adds the suites that read the sources. The native tests and the engines still run everything.
        whole = not (shared and layer == 'runtime')
        if not whole and 'dotnet-smoke' in self.path_suites[path]:
            self._add_why('[runtime] smoke of every feature (ownership.everything, through the native library)', path, 'dotnet',
                          {name for feature in self.graph.features for name in self.graph.smoke(feature, 'dotnet')})
        if not shared and self.graph.required.match(path):
            self.unassigned.append(path)
        for kind, suite in KIND_SUITES.items():
            if suite in self.path_suites[path] and (layer != 'editor' or kind == 'dotnet') and (whole or kind != 'dotnet') and kind not in every:
                cause = 'is shared by every feature (ownership.everything)' if shared else 'is in no feature'
                self.notes.append(f'every {kind} test: {path} {cause}')
                every.add(kind)

    def _split_ctests(self) -> tuple[list[str], list[str]]:
        """#255: the selected ctests that native-ctest runs, and those labelled fixture (liberafx_fixture_tests(...) in
        Core/tests/cmake/*.cmake)."""
        if 'ctest' not in self.scope:
            return [], []
        labelled = [name for file in sorted((self.repository / 'Core/tests/cmake').glob('*.cmake'))
                    for names in re.findall(r'liberafx_fixture_tests\(([^)]*)\)', file.read_text(encoding='utf-8-sig')) for name in names.split()]
        fixture = [name for name in self.scope['ctest'] if any(is_cmake_name(pattern, name) for pattern in labelled)]
        plain = [name for name in self.scope['ctest'] if name not in fixture]
        if 'native-fixture-ctest' in self.whole:
            return plain, []   # an empty list is every test
        if not fixture and self.reasons.pop('native-fixture-ctest', None):
            # None of them reads fixtures: no native-fixture-ctest, and no fixtures-regen only for it.
            for needed, suites in self.required_by.items():
                if 'native-fixture-ctest' in suites:
                    suites.remove('native-fixture-ctest')
                if not suites and needed not in self.direct:
                    self.reasons.pop(needed, None)
            self._update()
        return plain, fixture

    # --- The selection as data ---------------------------------------------------------------------------------------
    def as_data(self) -> dict:
        """In the names --tests takes: whole suites, tests per kind ('*' = every test) and why. The local CI reads it."""
        tests = {kind: self.scope.get(kind, [test_names.EVERY]) for kind, suite in KIND_SUITES.items() if suite in self.reasons}
        of_kinds = {*KIND_SUITES.values(), 'native-fixture-ctest'}   # the last one follows native-ctest
        why = [{'reason': reason, 'files': entry.files, 'tests': {kind: sorted(entry.tests[kind]) for kind in tests if kind in entry.tests}}
               for reason, entry in self.why.items()]
        return {'base': self.request.base, 'head': self.request.head, 'changed': self.changed,
                'suites': [suite for suite in self.selected if suite in self.direct and suite not in of_kinds],
                'tests': tests, 'why': [entry for entry in why if entry['tests']]}


def is_cmake_name(pattern: str, name: str) -> bool:
    """Is name a test that a CMake file registers as pattern? A ${...} in it matches anything."""
    return re.fullmatch('.*'.join(re.escape(part) for part in re.split(r'\$\{[^}]*\}', pattern)), name) is not None
