"""Selects the LIBERA FX test suites a change needs (test impact selection), and optionally runs them.

Reads the files changed since --base (git diff <base>...HEAD, plus staged, unstaged and untracked files), matches them against
Tools/test-impact.json and prints the selected suites grouped by tier with the paths that triggered them. A path that no rule
maps selects everything (fail safe).

Within the selected suites, Tools/test-features.json (the feature graph) narrows the tests. Every changed file has a layer, and
the layer decides how far the change spreads:
  ui      (Views, axaml, translations, styles): only the UI tests that drive that view (per-view map, translation prefix, shared
          styles); no ctest, no engine tests, no downstream spread.
  editor  (ViewModels): the .NET tests of the owning features and the .NET smoke tests of their dependents.
  other   (compiler, models, runtime, tests): all tests of the owning features, and the smoke tests of every feature that
          depends on them (directly or through others).
A code path that belongs to no feature is warned about by name; it runs every test of the kinds it selects (a ui path runs the
shared-style suites instead). Each selected test is printed with the layer and the file that selected it.
docs/design/feature-graph.md draws the graph (python Tools/Write-FeatureGraph.py).

--check does not select anything: it lists tracked files that belong to no feature (exit 1) or match no rule of test-impact.json (exit 1), scripts that are not Python (exit 1, #315) and the views that no test drives.
Use it in CI.

--tests names the tests instead of reading a diff (Tools/liberatools/test_names.py: godot:<smoke>, dotnet:--switch, suite:<id>,
...), with the setup and fixtures they need. --selection-json writes the selection as data and stops; with --head it is for
<base>...<head> without checking that commit out. The local CI (Tools/LocalCi.py, #313) uses both.

A suite that was green is not run again while the checkout and everything beside it is as it was; the table says so ("kept: ...", docs/design/local-ci.md,
"Green results are kept"). --all-fresh, for a release, runs everything and makes the fixtures.

With --run the suites run in tier order (L0, Docs, L1, L2, L3) and the run stops at the first failure. Engine suites (L3) build
and launch Unreal, Godot or Unity: they are listed but only run with --include-engines, which needs the user's explicit go-ahead.

--only-suite a,b runs just the named suites, whatever the changed files select (their setup runs, the suites they require do not:
pass --fixtures). An unknown name is an error. A --run that ran no suite fails (exit 1, #305); only a change whose paths need no
suite (notes, skills) passes without running anything.

Engine versions (#246): everyday runs use one version per engine (unreal = UE 5.9, godot = Godot 4.8, unity = Unity 6.3 LTS).
--all-engine-versions, for the pre-release run, adds every other supported version: unreal-5.8 (UE 5.8, its own project with a
copy of the plugin: --unreal58-project) and unity-7 (Unity 7.0: --unity7-exe, --unity7-project). Godot has one supported version
(4.8 is the minimum since #285). Each runs whenever its everyday suite is selected, with the same tests. Naming Unreal58 or
Unity7 in --engines adds that one alone.

--before-main adds the suites that are too slow for every run ("beforeMain" in test-impact.json: unreal-single-files), whatever
changed. The last run of a batch and the pre-release run (--all-engine-versions has it too) need them; no changed file selects them.

Machine-local defaults (#282) come from local-test-paths.json, outside every checkout so all worktrees share it
(LIBERAFX_LOCAL_TEST_PATHS, else the one in the test workspace). Its keys are GodotExe, UnityExe, Unity7Exe, UnrealProject,
Unreal58Project, ... for --godot-exe and so on, and GodotCppDir, which becomes GODOT_CPP_DIR for the Godot builds unless that is
already set. An option on the command line wins.

Examples:
  python Tools/Select-Tests.py
  python Tools/Select-Tests.py --base HEAD~3 --show-commands
  python Tools/Select-Tests.py --paths Plugins/Godot/src/Foo.cpp
  python Tools/Select-Tests.py --check
  python Tools/Select-Tests.py --run --engines None
  python Tools/Select-Tests.py --run --only-suite gpu-core,docs-links
  python Tools/Select-Tests.py --run --include-engines --engines Unreal --unreal-project C:/UE/Test/Test.uproject
  python Tools/Select-Tests.py --run --include-engines --engines Unity,Unity7 --unity-project <dir> --unity7-exe <exe> --unity7-project <dir>
  python Tools/Select-Tests.py --base main --run --include-engines --all-engine-versions <everyday engine options>
      --unreal58-project <5.8 copy .uproject> --unity7-exe <7.0 Unity> --unity7-project <dir>"""
import argparse
import json
import os
import re
import sys
from pathlib import Path

from liberatools import engine_lock, engine_run, kept_results, paths, processes, suite_run, test_names, test_selection
from liberatools.suite_run import say, slashes
from liberatools.test_names import KIND_SUITES
from liberatools.test_selection import FeatureGraph, ImpactMap, Request, Selection, unique

ENGINES = ('Unreal', 'Unreal58', 'Godot', 'Unity', 'Unity7', 'None')
OTHER_VERSIONS = {'Unreal': 'Unreal58', 'Unity': 'Unity7'}
MACHINE_OPTIONS = ('unreal_engine_root', 'unreal_project', 'unreal58_engine_root', 'unreal58_project', 'godot_exe', 'godot_build_dir',
                   'unity_exe', 'unity_project', 'unity7_exe', 'unity7_project')
# The options a child run of one parallel suite gets a value of its own for, or must not have.
NOT_FOR_CHILDREN = ('run', 'include_engines', 'only_suite', 'skip_setup', 'fixtures', 'work_root', 'fresh_work_root', 'show_commands',
                    'serial_engines', 'engines', 'check')


def names(values: list[str] | None) -> list[str]:
    """"a,b" and "a b" are both two names."""
    return unique(name.strip() for value in values or [] for name in value.split(',') if name.strip())


def test_list(text: str) -> str:
    return '@' + os.path.abspath(text[1:]) if text.startswith('@') else text


def read_options() -> tuple[argparse.Namespace, list[str]]:
    """The options, and the command that starts a child run with those given here."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    parser.add_argument('--all-fresh', action='store_true')
    parser.add_argument('--base', default='origin/main')
    parser.add_argument('--head', default='HEAD')
    for name in ('--paths', '--only-suite', '--engines'):
        parser.add_argument(name, nargs='+')
    parser.add_argument('--tests', nargs='+', type=test_list)
    for name in ('--all', '--check', '--no-uncommitted', '--include-engines', '--all-engine-versions', '--before-main', '--run', '--show-commands',
                 '--serial-engines', '--no-captures', '--fresh-work-root', '--skip-setup'):
        parser.add_argument(name, action='store_true')
    for name in ('--selection-json', '--work-root', '--fixtures', '--map-path', '--features-path', *MACHINE_OPTIONS):
        parser.add_argument('--' + name.strip('-').replace('_', '-'), type=os.path.abspath)
    options = parser.parse_args()
    if options.all_fresh:
        os.environ[kept_results.VARIABLE] = os.environ.get(kept_results.VARIABLE) or 'fresh'   # a child run inherits it
        os.environ['LIBERAFX_FIXTURE_CACHE'] = 'off'
    child = [sys.executable, os.path.abspath(__file__)]
    for name, value in vars(options).items():
        if name not in NOT_FOR_CHILDREN and value != parser.get_default(name):
            child += [f"--{name.replace('_', '-')}", *([] if value is True else value if isinstance(value, list) else [value])]
    wrong = [name for name in names(options.engines) if name.lower() not in map(str.lower, ENGINES)]
    if wrong:
        parser.error(f"--engines: unknown {', '.join(wrong)}; use {', '.join(ENGINES)}")
    return options, child


def add_machine_defaults(options: argparse.Namespace) -> None:
    given = os.environ.get('LIBERAFX_LOCAL_TEST_PATHS')
    file = Path(given) if given else paths.WORKSPACE / 'local-test-paths.json'
    if file.is_file():
        for key, value in json.loads(file.read_text(encoding='utf-8-sig')).items():
            name = re.sub('(?<=[a-z0-9])(?=[A-Z])', '_', key).lower()
            if name == 'godot_cpp_dir':
                os.environ.setdefault('GODOT_CPP_DIR', value)
            elif hasattr(options, name) and not getattr(options, name):
                setattr(options, name, value)
    for name, value in paths.ENGINE_ROOTS.items():
        setattr(options, name, getattr(options, name) or value)


def machine_values(options: argparse.Namespace) -> dict[str, str]:
    """The placeholders of test-impact.json that come from options."""
    values = {}
    for placeholder, option in suite_run.MACHINE.items():
        value = slashes(getattr(options, option.strip('-').replace('-', '_')))
        values[placeholder] = Path(value).stem if value and placeholder.endswith('ProjectName') else value
    return values


# --- Listing ---------------------------------------------------------------------------------------------------------
def some(items: list[str], count: int, separator: str = ', ') -> str:
    return separator.join(items[:count]) + (f' (+{len(items) - count} more)' if len(items) > count else '')


def show_graph(selection: Selection) -> None:
    say('\n== Feature graph (Tools/test-features.json)', 'cyan')
    for name, changed in selection.hits.items():
        say(f"  changed: {name} [{'+'.join(sorted(selection.hit_layers[name]))}] ({', '.join(changed[:2])})")
    if selection.downstream:
        say(f"  depends on them (smoke tests): {', '.join(selection.downstream)}")
    for note in selection.notes:
        say(f'  {note}', 'yellow')
    if selection.no_ui_test:
        say(f'  views no UI test drives (the closest tests are selected): {some(selection.no_ui_test, 6)}', 'yellow')
    kinds = [kind for kind, suite in KIND_SUITES.items() if suite in selection.reasons]
    for kind in kinds:
        tests = selection.scope.get(kind)
        say(f"  {kind}: {'every test' if tests is None else ' '.join(tests) or '(none: the suite is skipped)'}", 'grey')
    if selection.why:
        say('  why each test (layer, rule, files):', 'cyan')
    for reason, why in selection.why.items():
        shown = {kind: sorted(why.tests[kind]) for kind in kinds if kind in why.tests}
        if shown:
            say(f"    {reason}{': ' + some(why.files, 3) if why.files else ''}", 'grey')
        for kind, tests in shown.items():
            say(f"        {kind}: {some(tests, 8, ' ')}", 'grey')


def show_selection(selection: Selection, options: argparse.Namespace) -> None:
    header = ('All suites (--all)' if options.all else 'the tests named with --tests' if options.tests else
              f'All suites: {selection.fail_safe}' if selection.fail_safe else f'{len(selection.changed)} changed path(s) from {selection.source}')
    say(f'Test impact selection: {header}')
    if selection.unmapped:
        say(f"Unmapped paths select everything; add a rule to Tools/test-impact.json: {', '.join(selection.unmapped)}", 'yellow')
    if not selection.selected:
        say('No suites selected.', 'green')
    if selection.unassigned:
        say(f'UNASSIGNED: {len(selection.unassigned)} changed file(s) belong to no feature; add them to Tools/test-features.json (until then they '
            f"run every test of the kinds they select, or the shared-style UI suites): {', '.join(selection.unassigned)}", 'yellow')
    if selection.hits or selection.notes or selection.why:
        show_graph(selection)
    impact = selection.impact
    steps = suite_run.Placeholders(suite_run.shown_values(selection, machine_values(options), options.fixtures), show_missing=True)
    for tier in impact.tiers:
        suites = [suite for suite in selection.selected if impact.suites[suite]['tier'] == tier['id']]
        if suites:
            say(f"\n== {tier['name']}", 'cyan')
        for suite in suites:
            definition = impact.suites[suite]
            note = '  (engine: runs only with --run --include-engines)' if definition.get('engine') and not options.include_engines else ''
            say(f"  [{suite}] {definition['title']}{note}")
            for why, items in selection.reasons[suite].items():
                say(f"      because {why}{': ' + some(items, 3) if items else ''}", 'grey')
            if options.show_commands:
                for step in [step for setup in test_selection.setup_order(impact.setup, definition.get('setup', [])) for step in impact.setup[setup]['steps']]:
                    say(f'      setup> {steps.show(step, suite)}')
                for step in definition['steps']:
                    say(f'      > {steps.show(step, suite)}')
    if selection.filtered:
        say(f"\nFiltered out by --engines: {', '.join(selection.filtered)}", 'grey')


# --- The command -----------------------------------------------------------------------------------------------------
def nothing_selected(selection: Selection) -> int:
    """#305: only a change that needs no suite may pass without running one. No changed path at all is usually a wrong --base."""
    if selection.changed and not selection.filtered:
        say(f"\nNothing to run: no suite covers the changed paths ({', '.join(selection.changed[:5])}).", 'green')
        return 0
    cause = f"--engines leaves out {', '.join(selection.filtered)}" if selection.filtered else f"no changed path against '{selection.request.base}'"
    say(f'\nFAIL: nothing ran ({cause}).', 'red')
    return 1


def run(selection: Selection, options: argparse.Namespace, child_command: list[str]) -> int:
    work = Path(options.work_root or suite_run.default_work_root(selection.repository, options.fresh_work_root))
    say(f'\nRunning in tier order; work folder {slashes(work)}')
    suites = suite_run.SuiteRun(selection, suite_run.run_values(selection, machine_values(options), work, options.fixtures), suite_run.Options(
        engines_allowed=options.include_engines, serial=options.serial_engines, captures=not options.no_captures, skip_setup=options.skip_setup,
        fixtures=options.fixtures or '', child_command=tuple(child_command)))
    # regen-fixtures.py deletes its output folder first, so a regeneration never writes into --fixtures.
    if options.fixtures and suites.will_run('fixtures-regen'):
        suites.values['fixtures'] = slashes(work / 'fixtures')
        say(f"Fixtures are regenerated, so --fixtures is ignored; using {suites.values['fixtures']}", 'yellow')
    if missing := suites.missing_options():
        say(f"Cannot run: missing {', '.join(missing)}", 'red')
        return 1
    return suites.run()


def main() -> int:
    options, child_command = read_options()
    engine_run.open_output()
    add_machine_defaults(options)
    tools = paths.REPOSITORY / 'Tools'
    graph = FeatureGraph(Path(options.features_path or tools / 'test-features.json'))
    if options.check:
        passed, lines = test_selection.check_ownership(paths.REPOSITORY, graph)
        for line in lines:
            say(line, 'red' if line.startswith('FAIL') else 'green' if line.startswith('OK') else '')
        return 0 if passed else 1
    impact = ImpactMap(Path(options.map_path or tools / 'test-impact.json'))
    only = [name.lower() for name in names(options.only_suite)]
    unknown = [name for name in only if name not in impact.suites]
    if unknown or options.only_suite is not None and not only:
        say(f"Unknown suite in --only-suite: {', '.join(unknown) or '(no name)'}. Suites: {', '.join(impact.suites)}", 'red')
        return 1
    chosen = [name.lower() for name in names(options.engines) or ('Unreal', 'Godot', 'Unity')]
    engines = [name for name in ENGINES if name.lower() in chosen]
    if options.all_engine_versions:
        engines += [OTHER_VERSIONS[name] for name in engines if name in OTHER_VERSIONS and OTHER_VERSIONS[name] not in engines]
    try:
        selection = Selection(paths.REPOSITORY, impact, graph, Request(
            base=options.base, head=options.head, everything=options.all, engines=tuple(engines), only_suites=only,
            before_main=options.before_main or options.all_engine_versions,
            uncommitted=not options.no_uncommitted and options.head == 'HEAD',   # they belong to the checkout, not to --head
            paths=names(options.paths) or None, named=test_names.read_test_names(options.tests) if options.tests else None))
        if options.selection_json:
            engine_run.write_json(Path(options.selection_json), selection.as_data())
            return 0
        show_selection(selection, options)
        if not options.run:
            return 0
        return run(selection, options, child_command) if selection.selected else nothing_selected(selection)
    except (OSError, ValueError, engine_lock.LockTimeout) as error:
        say(f'FAIL: {error}', 'red')
        return 1


if __name__ == '__main__':
    os.environ.setdefault('LIBERAFX_WARNINGS_AS_ERRORS', '1')   # the builds of the suites fail on a warning, as CI
    with processes.children_end_with_me():
        sys.exit(main())
