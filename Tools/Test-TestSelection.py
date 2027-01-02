"""Checks Tools/Select-Tests.py: what it selects, how it runs it, and the data it reads (#238).

Native tests are registered per feature in Core/tests/cmake/<feature>.cmake. This check fails when:
- Core/CMakeLists.txt registers a test itself (add_test belongs in Core/tests/cmake/);
- a registration file is not named after a feature of Tools/test-features.json;
- the name of a registered test cannot be read (Tools/liberatools/native_tests.py: a feature has the tests and sources of its file);
- a test a feature lists under tests.ctest is registered nowhere, or in its own file, which says it already;
- a test that reads compiler fixtures (registered inside an if(...LIBERAFX_RUNTIME_FIXTURE_ROOT...) block, with the root in its
  command, or with LIBERAFX_RUNTIME_FIXTURE_ROOT or SKIP_RETURN_CODE 77 in its set_tests_properties) is not in its file's
  liberafx_fixture_tests(...), so native-ctest would skip it silently (#255);
- a native test reads an environment variable that no registration sets, so the checks behind it never run (#305);
- changing one feature's registration file selects more than native ctest and this check (docs-links), or misses that feature's
  tests; changing Core/CMakeLists.txt itself stops selecting every suite;
- Tests/Program.cs has a layout Select-Tests cannot read, an args check naming no --switch literal, or a .NET test a feature
  lists that no switch block registers (#260: a change to one block selects only its switches);
- the other engine versions' suites (unreal-5.8, unity-7) run without --all-engine-versions, or do not follow their everyday suite
  with it (#246);
- --tests (named tests) or --selection-json (the selection as data), which the local CI builds on, stop working (#313);
- a file that the check of a generated table reads does not select that check (the suite generated-code), or selects it alone
  although no rule knows the file;
- a file that the Shader SDK writes does not select its drift check (the suite shader-sdk), or that suite is not the first;
- a Tools/Write-*.py or Generate-*.py with --check is a step of no suite, or generated-code runs one without knowing what it reads;
- --check lets a script pass that is not Python (#315);
- a C# file that a compiler fixture is written with does not select fixtures-regen and the tests that read the fixture, or a
  switch of regen-fixtures.py leads to no file (Tools/liberatools/fixture_use.py, #597);
- --check lets a .NET test pass that is in no feature (#597);
- a Godot smoke plays a package that its files in smokes.json do not list (#410);
- run-ue-tests.py passes a fixture argument that no source of the Unreal plugins reads (#635);
- a run (here of made-up suites) forgets a suite, a step's checks or the failed tests' names, or passes when nothing ran (#305)."""
import collections
import contextlib
import copy
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from unittest import mock

from liberatools import files, fixture_use, native_tests, paths, program_switches, suite_run, test_names, test_selection
from liberatools import questions as questions_of_graph
from liberatools.test_selection import FeatureGraph, ImpactMap, Request, Selection, is_cmake_name

TOOLS = paths.REPOSITORY / 'Tools'
SELECT = TOOLS / 'Select-Tests.py'
REGISTRATIONS = sorted((paths.REPOSITORY / 'Core/tests/cmake').glob('*.cmake'))
failures: list[str] = []
graph, impact = FeatureGraph(TOOLS / 'test-features.json'), ImpactMap(TOOLS / 'test-impact.json')


def check(condition: object, message: str) -> None:
    if not condition:
        failures.append(message)


def read(path: Path | str) -> str:
    return (paths.REPOSITORY / path).read_text(encoding='utf-8-sig')


# --- The registration of native tests --------------------------------------------------------------------------------
def calls(text: str, name: str) -> list[tuple[int, str]]:
    """Where each call of a CMake command starts, and what stands between its brackets."""
    found = []
    for match in re.finditer(rf'\b{name}\s*\(', text):
        depth, end = 1, match.end()
        while depth and end < len(text):
            depth += {'(': 1, ')': -1}.get(text[end], 0)
            end += 1
        found.append((match.start(), text[match.end():end - 1]))
    return found


def fixture_readers(text: str) -> set[str]:
    ranges, stack = [], []
    for line in re.finditer(r'^[ \t]*(if|endif)\s*\((.*)$', text, re.MULTILINE):
        if line[1] == 'if':
            stack.append((line.start(), 'LIBERAFX_RUNTIME_FIXTURE_ROOT' in line[2]))
        elif stack:
            start, reads = stack.pop()
            ranges += [(start, line.start())] if reads else []
    names = set()
    for start, body in calls(text, 'add_test'):
        if 'LIBERAFX_RUNTIME_FIXTURE_ROOT' in body or any(first <= start < last for first, last in ranges):
            names.add(re.match(r'\s*NAME\s+(\S+)', body)[1])
    for _, body in calls(text, 'set_tests_properties'):
        if 'LIBERAFX_RUNTIME_FIXTURE_ROOT' in body or re.search(r'SKIP_RETURN_CODE\s+77', body):
            names.update(re.split(r'\bPROPERTIES\b', body)[0].split())
    return names


def registrations() -> tuple[set[str], set[str]]:
    """Checks the files; returns every registered and every fixture-labelled name."""
    for name in native_tests.registered(read('Core/CMakeLists.txt')):
        failures.append(f'Core/CMakeLists.txt registers {name}; register it in Core/tests/cmake/<feature>.cmake instead.')
    registered, labelled = set(), set()
    by_hand = {feature['id']: feature for feature in graph.written['features']}
    for file in REGISTRATIONS:
        names, shown = native_tests.registered(read(file)), f'Core/tests/cmake/{file.name}'
        registered.update(names)
        if file.stem == 'shared':
            continue
        if file.stem not in graph.features:
            failures.append(f'{shown} is not named after a feature of Tools/test-features.json.')
            continue
        for name in names:
            check('${' not in name, f'{shown}: the name {name} cannot be read (Tools/liberatools/native_tests.py). Write the names of the loop out.')
        twice = {*names, shown, *native_tests.sources(read(file))} & {*by_hand[file.stem]['paths'], *by_hand[file.stem].get('tests', {}).get('ctest', [])}
        check(not twice, f"{shown} says it already; take it out of the feature '{file.stem}' in Tools/test-features.json: {sorted(twice)}")

    def is_registered(name: str) -> bool:
        return any(is_cmake_name(pattern, name) for pattern in registered)
    for feature in graph.features:
        for name in graph.tests(feature, 'ctest'):
            check(is_registered(name), f"Feature '{feature}' lists ctest {name}, which no Core/tests/cmake/*.cmake registers.")
    # #255: the tests a registration file must label fixture, and the ones it labels.
    for file in REGISTRATIONS:
        shown = f'Core/tests/cmake/{file.name}'
        own = {name for _, body in calls(read(file), 'liberafx_fixture_tests') for name in body.split()}
        labelled |= own
        for name in fixture_readers(read(file)):
            # A generated name (a foreach over packages) is labelled by listing every name it makes.
            check(any(is_cmake_name(name, label) for label in own) if '${' in name else name in own,
                  f"{shown}: {name} reads compiler fixtures but is not in the file's liberafx_fixture_tests(...) (#255).")
        for name in own:
            check(is_registered(name), f'{shown} labels {name} fixture, but no file registers it.')
    # #305: checks behind a variable nobody sets never run, and the test still passes.
    text = '\n'.join(map(read, REGISTRATIONS))
    for file in [file for file in (paths.REPOSITORY / 'Core/tests').rglob('*') if file.suffix in ('.cpp', '.h')]:
        for variable in re.findall(r'getenv\("([A-Z0-9_]+)"\)', file.read_text(encoding='utf-8', errors='replace')):
            check(re.search(rf'\b{variable}=', text),
                  f'Core/tests/{file.name} reads {variable}, which no Core/tests/cmake registration sets: its checks never run (#305).')
    return registered, labelled


def without_a_list(folder: Path) -> None:
    """#597: a feature has what its registration file says: the file, the tests, also of a loop or a function, and their sources."""
    text = '''# add_test(NAME gone COMMAND x)
add_executable(plain tests/Vm/Plain.cpp tests/Vm/Shared.cpp)
add_test(NAME plain COMMAND plain tests/${unknown}.txt)
foreach(part IN ITEMS one two)
    add_executable(loop_${part} tests/Loop/${part}.cpp)
    add_test(NAME loop_${part} COMMAND loop_${part})
endforeach()
if(ROOT)
    foreach(package a/First
            b/second-one)
        get_filename_component(name "${package}" NAME)
        add_test(NAME play_${name} COMMAND x -DPACKAGE=${package})
    endforeach()
endif()
function(program name)
    add_test(NAME ${name} COMMAND ${name} ${ARGN})
endfunction()
program(called_c library)
foreach(entry IN LISTS entries)
    add_test(NAME ${entry} COMMAND x)
endforeach()
'''
    names, files_named = native_tests.registered(text), native_tests.sources(text)
    check(names == ['plain', 'loop_one', 'loop_two', 'play_First', 'play_second-one', 'called_c', '${entry}'], f'The tests of a registration file are {names}.')
    check(files_named == [f'Core/tests/{name}.cpp' for name in ('Vm/Plain', 'Vm/Shared', 'Loop/one', 'Loop/two')], f'The sources of a registration file are {files_named}.')
    (folder / 'new.cmake').write_text(text)
    data = {'features': [{'id': 'new', 'paths': ['a.h'], 'tests': {'ctest': ['of_another', 'plain']}}, {'id': 'none', 'paths': []}], 'ownership': {'everything': ['Core/tests/Vm/Sh*']}}
    new, none = native_tests.with_native_tests(data, folder)['features']
    check(new['paths'] == ['a.h', 'Core/tests/cmake/new.cmake', *(f'Core/tests/{name}.cpp' for name in ('Vm/Plain', 'Loop/one', 'Loop/two'))]
          and new['tests']['ctest'] == [*names, 'of_another'] and none == {'id': 'none', 'paths': []}, f'A feature with a registration file: {data}')


def fixtures_select_their_readers(folder: Path) -> None:
    """#597: a C# file that a fixture is written with selects the engine and native tests that read it, and no list says so."""
    code = fixture_use.Code({
        'A.cs': 'namespace X;\ninternal static class A\n{\n    public static void Write(string to) => Save(B.Graph().Lit(), to);\n'
                '    private static void Save(object graph, string to)\n    {\n        new Saved(graph).To(to); // C.Never()\n    }\n    public static void Test() => D.Check();\n}\n',
        'B.cs': 'internal static partial class B\n{\n    public static object Graph() => E.Kind.One;\n}\n', 'B.Other.cs': 'internal static partial class B\n{\n    public static void Other() { }\n}\n',
        'C.cs': 'internal static class C\n{\n    public static void Never() { }\n}\n', 'D.cs': 'internal static class D\n{\n    public static void Check() { }\n}\n',
        'E.cs': 'internal static class E\n{\n    internal enum Kind { One }\n}\n', 'Lit.cs': 'internal static class Extensions\n{\n    public static object Lit(this object graph) => graph;\n}\n',
        'Saved.cs': 'internal sealed record Saved(object Graph)\n{\n    public void To(string path) { }\n}\n'})
    found = code.files('LiberaFx.Tests.A.Write(args[1]);')
    check(found == {'A.cs', 'B.cs', 'E.cs', 'Lit.cs', 'Saved.cs'}, f'The files that A.Write is made of are {sorted(found)}.')

    use = impact.fixtures
    code, blocks = fixture_use.Code({path: read(path) for path in use.writers}), read(program_switches.PROGRAM).split('\n')
    found = collections.defaultdict(set)
    for block in program_switches.read_blocks(blocks, set()) or []:
        for switch in block.names:
            found[switch] |= code.files('\n'.join(blocks[block.start - 1:block.end]))
    for switch in use.switches:
        check(found[switch], f'regen-fixtures.py writes with {switch}, but no file of Tests/ is found that does it.')
    for kind, player in questions_of_graph.SHARED_PLAYERS.items():
        check(len(use.readers[kind][player]) > 20, f'The shared tests of {kind} read only {sorted(use.readers[kind][player])}.')
        check(sum(bool(places) for places in use.readers[kind].values()) > 60, f'Hardly a test of {kind} is found to read a fixture.')
    found = native_tests.fixture_readers('''set(batch "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
add_executable(all_tests tests/Host/AllTests.cpp)
add_test(NAME one COMMAND x "${batch}/A.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pp/b")
add_test(NAME plain COMMAND x)
add_test(NAME all COMMAND all_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
set_tests_properties(plain PROPERTIES ENVIRONMENT "X=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/rt")
''')
    check(found == {'one': ({'batch', 'pp'}, []), 'plain': ({'rt'}, []), 'all': (set(), ['Core/tests/Host/AllTests.cpp'])}, f'The fixtures of native tests: {found}')
    labelled = registrations()[1]
    # It reads what Converter/Gpu.Tests exports, no writer of Tests/.
    silent = {name for name in labelled if '$' not in name and not use.readers['ctest'].get(name)} - {'liberafx_fluid2d_contract_fixture_tests'}
    check(not silent, f'These native tests read fixtures, but which ones is not found: {sorted(silent)}')
    # Only a native test reads what this one writes.
    found = selection('Tests/LogicalSignalTests.cs')
    check({'fixtures-regen', 'native-fixture-ctest'} <= set(found.selected) and set(use.read_by(use.places('Tests/LogicalSignalTests.cs'))['ctest']) <= set(found.fixture_ctests),
          f'Tests/LogicalSignalTests.cs selects {found.selected} with {found.fixture_ctests}.')
    # Its folder is pp. The feature's own tests and those of the features that depend on it run as well.
    found = selection('Tests/PostProcessTests.cs')
    check(use.places('Tests/PostProcessTests.cs') == {'pp'} and {'fixtures-regen', 'godot', 'unity', 'unreal'} <= set(found.selected), f'Tests/PostProcessTests.cs selects {found.selected}.')
    for kind, test in (('godot', 'post_process_controller_smoke'), ('unity', 'LiberaFx.Unity.Editor.LiberaPostProcessControllerVerification.Run'), ('unreal', 'Libera.Runtime.PostProcessRadialBlur')):
        check(test in found.scope.get(kind, []), f'Tests/PostProcessTests.cs does not select {kind} {test}: {found.scope.get(kind, "every test")}')
        own = {*use.read_by({'pp'})[kind], *(name for feature in graph.owners('Tests/PostProcessTests.cs') for name in graph.tests(feature, kind))}
        check(set(found.scope.get(kind, [])) <= own, f'Tests/PostProcessTests.cs selects tests of {kind} that neither read its fixtures nor belong to its feature: {found.scope.get(kind)}')
    ruled = Selection(paths.REPOSITORY, impact, graph, Request(paths=['Tests/PostProcessTests.cs', 'Plugins/Godot/Tests/advance_failure_smoke.gd']))
    dependent = {name for feature in ruled.downstream for name in graph.smoke(feature, 'godot')}
    check(dependent and dependent <= set(ruled.scope['godot']), 'Where a rule selects the engine as well, the tests of the dependent features are lost.')
    check('fixtures-regen' not in selection('Tests/CommentMarkupTests.cs').selected, 'A test that writes no fixture makes the fixtures anew.')

    # The local CI selects in a folder with few files: the others come from git.
    done = subprocess.run(['git', 'rev-parse', '--absolute-git-dir'], cwd=paths.REPOSITORY, capture_output=True, text=True, check=True)
    (folder / 'none').mkdir()
    with mock.patch.dict(os.environ, {'GIT_DIR': done.stdout.strip()}):
        there = fixture_use.texts(folder / 'none', 'Tests/Engines/*.py', fixture_use.GODOT)
    check(len(there) > 90 and 'smokes' in json.loads(there[fixture_use.GODOT]), f'Without the files, git gives {len(there)} of them.')


def steps_select_their_suite() -> None:
    """#597: a script that a suite checks with selects the suite, and no rule says so."""
    suites = json.loads(read('Tools/test-impact.json'))['suites']
    scripts = {(name, step['run'][1]) for name in ('generated-code', 'docs-links', 'local-ci') for step in suites[name]['steps']}
    check(len(scripts) > 40 and scripts <= set(impact.checks), f'These steps do not select their suite: {sorted(scripts - set(impact.checks))}')
    for suite, script in scripts:
        found = selection(script)
        check(suite in found.selected and not found.unmapped, f'{script} is a step of {suite}, but selects {found.selected}.')
    made_up = ImpactMap(TOOLS / 'test-impact.json')
    made_up.checks = [*made_up.checks, ('docs-links', 'Tools/Test-New.py')]
    found = Selection(paths.REPOSITORY, made_up, graph, Request(paths=['Tools/Test-New.py']))
    check(found.selected == ['docs-links'] and not found.unmapped, f'A new script of docs-links selects {found.selected}.')
    for step, checks in ((['{python}', 'Tools/A.py'], True), (['{python}', 'Tools/A.py', '--check'], True), (['{python}', 'Tools/A.py', '--output', '{work}'], False),
                         (['{python}', 'Tests/A.py'], False), (['dotnet', 'Tools/A.py'], False)):
        check(bool(test_selection.check_scripts({'steps': [{'run': step}, {'manual': 'x'}]})) == checks, f'The step {step} is taken for a check, or not for one.')


# --- What is selected ------------------------------------------------------------------------------------------------
def selection(path: str, **request) -> Selection:
    return Selection(paths.REPOSITORY, impact, graph, Request(paths=[path], **request))


def selected(registered: set[str], labelled: set[str]) -> None:
    # A few representative features: one plain, one inside the interop block, one with fixture-bound tests.
    for feature in ('bake', 'live-game', 'cpu-particles'):
        path = f'Core/tests/cmake/{feature}.cmake'
        check((paths.REPOSITORY / path).is_file(), f'Missing {path}.')
        found = selection(path)
        own = graph.tests(feature, 'ctest')
        # docs-links runs this check itself; nothing else (no engine, .NET or packaging suite) may come along, except the
        # fixture-reading tests' suite and its fixtures when the feature has such tests (#255).
        expected = {'native-ctest', 'core-compile', 'docs-links', *(('fixtures-regen', 'native-fixture-ctest') if labelled & set(own) else ())}
        check(set(found.selected) == expected, f'{path} selects {found.selected}; expected only {sorted(expected)}.')
        check(set(own) <= set(found.scope['ctest']), f"{path} does not select its own tests {set(own) - set(found.scope['ctest'])}.")
        check(len(found.scope['ctest']) < len(registered), f'{path} selects every ctest.')
    everything = selection('Core/CMakeLists.txt')
    for suite in ('native-ctest', 'core-compile', 'dotnet-smoke', 'unreal', 'godot', 'unity', 'packaging-verify'):
        check(suite in everything.selected, f'Core/CMakeLists.txt no longer selects {suite}.')
    # #246: everyday runs use one version per engine; the others follow their everyday suite when asked for.
    engines = ('Unreal', 'Godot', 'Unity', 'Unreal58', 'Unity7')
    others = {'unreal-5.8', 'unreal-ship-clean', 'unity-7'}
    check(not others & set(everything.selected), 'The other engine versions are selected without being asked for.')
    check(others <= set(selection('Core/CMakeLists.txt', engines=engines).selected), 'The other engine versions do not follow their everyday suites.')
    check(not others & set(selection('Plugins/Godot/Tests/smokes.json', engines=engines).selected),
          'A Godot-only change selects another engine version; Godot has one (4.8).')
    # What the shipped Unreal plugin is built from, also when no Unreal test is concerned.
    for path in ('Core/Source/Vm/LbVfxProgram.cpp', 'Core/include/liberafx/liberafx.h', 'Plugins/Unreal/Install-LiberaRuntimeForUnreal.py',
                 'Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaTests/Private/Runtime/LiberaSharedMaterialTests.cpp',
                 'Tools/Export-EngineSdk.py', 'Tools/Build-UnrealBinaryPlugin.py', 'Tools/liberatools/packaging.py'):
        check('unreal-ship' in selection(path).selected, f'{path} does not select unreal-ship.')
    # A path no rule knows selects everything; notes select nothing.
    unknown = selection('some/new.thing')
    # Slow ones run before a merge to main, or by name; no changed path selects them.
    slow = {suite for suite, about in impact.suites.items() if about.get('beforeMain')}
    check(slow == {'unreal-single-files'}, f'The suites that run only before a merge to main are {slow}.')
    check(not slow & {*everything.selected, *unknown.selected, *Selection(paths.REPOSITORY, impact, graph, Request(everything=True)).selected},
          'A changed path or --all selects a suite that runs only before a merge to main.')
    check(slow <= set(selection('AGENTS.md', before_main=True).selected), '--before-main leaves out its own suites.')
    named = Request(named=test_names.read_test_names(['suite:unreal-single-files']))
    check(slow <= set(Selection(paths.REPOSITORY, impact, graph, named).selected), 'The CI cannot name the suite unreal-single-files.')
    check(set(impact.suites) - others - slow == set(unknown.selected) and unknown.unmapped and not unknown.scope,
          f'An unmapped path selects {unknown.selected} with only {unknown.scope}.')
    check(not selection('AGENTS.md').selected, 'A change to the notes selects a suite.')



def named_suites(labelled: set[str]) -> None:
    """A suite asked for by its own name runs whole, whatever single tests stand beside it (run 20261222-203455 lost one)."""
    def arguments(names: str, suite: str) -> str | None:
        found = Selection(paths.REPOSITORY, impact, graph, Request(named=test_names.read_test_names([names]), engines=('Unreal', 'Godot', 'Unity', 'Unreal58', 'Unity7')))
        if suite not in found.selected:
            return None
        filled = suite_run.Placeholders(suite_run.shown_values(found, {}, ''), show_missing=True)
        return ' '.join(filled.show(step, suite) for step in impact.suites[suite]['steps'])
    fixture, whole = min(labelled), '-R . -L fixture'
    for beside in ('', 'ctest:liberafx_runtime_tests', f'ctest:{fixture}', f'ctest:liberafx_runtime_tests,ctest:{fixture}', 'ctest:*'):
        found = arguments(f'suite:native-fixture-ctest,{beside}', 'native-fixture-ctest')
        check(found and whole in found, f'suite:native-fixture-ctest beside "{beside}" runs {found}.')
    check(arguments('ctest:liberafx_runtime_tests', 'native-fixture-ctest') is None, 'A plain ctest brings the fixture suite along.')
    check(fixture in (arguments(f'ctest:{fixture}', 'native-fixture-ctest') or ''), f'{fixture} alone does not run in the fixture suite.')
    check(arguments('suite:fixtures-regen,ctest:liberafx_runtime_tests', 'fixtures-regen'), 'suite:fixtures-regen is lost beside a plain ctest.')
    for suite, test, every in (('unreal-5.8', 'unreal:Libera.Runtime.PerView', '--filter StartsWith:Libera '), ('unity-7', 'unity:Some.Verification', '--methods all ')):
        found = arguments(f'suite:{suite},{test}', suite)
        check(found and every in found, f'suite:{suite} beside {test} runs {found}.')
        found = arguments(test, test_names.KIND_SUITES[test.partition(':')[0]])
        check(found and every not in found, f'{test} alone runs {found}.')


def spread(folder: Path) -> None:
    """How far a change spreads in a made-up graph: base <- middle <- top, and one feature that depends on nothing."""
    def feature(name: str, *depends: str) -> dict:
        return {'id': name, 'paths': [f'{name}/**'], 'dependsOn': list(depends), 'smoke': {'dotnet': [f'--{name}-s'], 'godot': [f'{name}_s']},
                'tests': {'dotnet': [f'--{name}', f'--{name}-s', f'--{name}-view'], 'godot': [name, f'{name}_s']}, 'ui': [f'--{name}-view']}
    tested, pictures = feature('tested', 'other'), feature('pictures', 'other')
    tested['paths'], pictures['paths'] = ['Tests/CurveLutTests.cs', 'Tests/made-up.txt'], ['Tests/Made*Capture.cs', 'pictures/**']
    pictures['tests']['dotnet'] = pictures['smoke']['dotnet'] = ['--picture']
    above = feature('above', 'tested')
    data = {'features': [feature('base'), feature('middle', 'base'), feature('top', 'middle'), feature('other'), tested, above, pictures], 'translations': {'Base': 'base'},
            'reads': [{'test': '--reader', 'paths': ['base/read.*', 'loose/read.*', 'loose/all.*']}], 'atLanding': {'tests': ['--picture']},
            'layers': {'tests': ['Tests/**'], 'ui': ['**/*.axaml', 'Editor/Assets/Translations/**'], 'editor': ['**/Vm*'], 'compiler': [], 'runtime': ['**/*.cpp']},
            'views': [{'paths': ['base/Mapped.axaml'], 'tests': ['--mapped'], 'driven': False}], 'sharedStyles': {'paths': ['App.axaml'], 'tests': ['--styles']},
            'ownership': {'required': ['loose/**'], 'everything': ['loose/all.*']}}
    file = folder / 'spread.json'
    file.write_text(json.dumps(data))
    made_up = FeatureGraph(file)
    rules = [('All', test_selection.Globs(['**']), test_selection.Globs([]), ['dotnet-smoke', 'godot'])]
    own_map = ImpactMap(TOOLS / 'test-impact.json')
    own_map.rules = rules
    every_base, smokes = ['--base', '--base-s', '--base-view'], ['--middle-s', '--top-s']
    for path, dotnet, godot, note in (
            ('base/a.cpp', every_base + smokes, ['base', 'base_s', 'middle_s', 'top_s'], ''), ('base/VmA.cs', every_base + smokes, [], ''),
            ('middle/a.cpp', ['--middle', '--middle-s', '--middle-view', '--top-s'], ['middle', 'middle_s', 'top_s'], ''),
            ('base/View.axaml', ['--base-view'], [], ''), ('base/Mapped.axaml', ['--mapped'], [], 'no_ui_test'), ('App.axaml', ['--styles'], [], ''),
            ('Editor/Assets/Translations/Base.ja.json', ['--base-view'], [], ''), ('new/View.axaml', ['--styles'], [], 'unassigned'),
            ('loose/a.cpp', None, None, 'unassigned'),
            # #649: a shared file of the runtime runs the smoke test of every feature, and who reads the file itself.
            ('loose/all.cpp', [f'--{name}-s' for name in ('above', 'base', 'middle', 'other', 'tested', 'top')] + ['--reader'], None, ''),
            ('base/read.cpp', every_base + smokes + ['--reader'], ['base', 'base_s', 'middle_s', 'top_s'], ''),
            # A test spreads to no dependent; the picture of a feature waits for the landing run unless its own code changed.
            ('Tests/made-up.txt', ['--tested', '--tested-s', '--tested-view'], ['tested', 'tested_s'], ''),
            ('Tests/MadeUpCapture.cs', ['--picture'], ['pictures', 'pictures_s'], ''), ('pictures/a.cpp', [], ['pictures', 'pictures_s'], ''),
            ('other/a.cpp', ['--above-s', '--other', '--other-s', '--other-view', '--tested-s'], ['above_s', 'other', 'other_s', 'pictures_s', 'tested_s'], ''), ('loose/VmA.cs', None, [], 'unassigned')):
        found = Selection(paths.REPOSITORY, own_map, made_up, Request(paths=[path]))
        noted = [name for name in ('no_ui_test', 'unassigned') if getattr(found, name)]
        given = suite_run.scope_values(found)['dotnetSwitches']   # #649: the runner takes no names for nothing, and --all for every suite
        check(given == (['--all'] if dotnet is None else sorted(dotnet)), f'{path}: run-dotnet-suites.py gets {given}.')
        check((found.scope.get('dotnet'), found.scope.get('godot')) == (None if dotnet is None else sorted(dotnet), godot) and noted == ([note] if note else []),
              f'A change to {path} runs {found.scope} and notes {noted}.')

    # #649: a deleted file runs the tests of those who owned it, and a test file also the switches that call its class.
    found = Selection(paths.REPOSITORY, own_map, made_up, Request(paths=['gone/a.cpp'], former={'gone/a.cpp': ['top']}))
    check(found.scope['dotnet'] == ['--top', '--top-s', '--top-view'], f'A deleted file of top runs {found.scope}.')
    called = Selection(paths.REPOSITORY, impact, graph, Request(paths=['Tests/PointSetCompilationTests.BoneSlots.cs'])).scope.get('dotnet') or []
    check('--event-points' in called and len(called) < 20, f'A part of PointSetCompilationTests runs {called}.')


def history() -> None:
    """#649: the suites that were red in the past are still selected by the files that were changed then."""
    replay = test_selection.load_script('Tools/Replay-TestSelection.py')
    written = json.loads(replay.HISTORY.read_text(encoding='utf-8'))
    for run, _, names in replay.replay(paths.REPOSITORY, written['runs'], impact, graph):
        if new := replay.unexpected(run, names, written['expected']):
            failures.append(f"{run['run']}: today's rules would miss {', '.join(new)}, red then (python Tools/Replay-TestSelection.py).")
    kept, graph.reads = graph.reads, []
    blind = {name for _, _, names in replay.replay(paths.REPOSITORY, written['runs'], impact, graph) for name in names}
    graph.reads = kept
    check({'--project-text', '--shader-sdk'} <= blind, f'Without "reads" the history misses only {blind}: it would not see a rule that loses something.')


def switch_blocks() -> None:
    """#260: a change to Tests/Program.cs is narrowed to the switches of the changed blocks."""
    known = graph.dotnet_switches()
    blocks = program_switches.read_blocks(read(program_switches.PROGRAM).split('\n'), known)
    if not blocks:
        failures.append('Tests/Program.cs: the Program class has a layout program_switches.py cannot read; Select-Tests would run every '
                        '.NET test for any change.')
        return
    for block in blocks:
        check(block.names or not block.args_if, f'Tests/Program.cs lines {block.start}-{block.end}: an args check that names no --switch '
              'literal; Select-Tests cannot narrow a change to it.')
    for name in known - {name for block in blocks for name in block.tests}:
        failures.append(f'A feature lists the .NET test {name}, which no Tests/Program.cs switch block registers.')
    text = ['internal static class Program', '{', '    private static int Main(string[] args)', '    {',   # 1-4
            '        if (args is ["--a"])', '        {', '            return A();', '        }',            # 5-8
            '        Shared();',                                                                           # 9
            '        if (args is ["--writer", var file])', '        {', '            Write(file);', '        }',   # 10-13
            '    }', '    private static int Guarded(string[] args)', '    {',                             # 14-16
            '        if (args is not ["--guard"])', '            return 1;', '        More();', '    }', '}']    # 17-21
    for hunk, expected in (('@@ -7 +7 @@', {'--a'}), ('@@ -12 +12 @@', set()), ('@@ -19 +19 @@', {'--guard'}), ('@@ -7 +7,6 @@', None),
                           ('@@ -9 +9 @@', None), ('@@ -3 +3 @@', None), ('@@ -8,1 +7,0 @@\n-            x', {'--a'}),
                           ('@@ -9,3 +8,0 @@\n-        if (args is ["--gone"])\n-        {\n-        }', set()), ('@@ -8,1 +8,0 @@\n-        Other();', None)):
        found = program_switches.changed_switches(hunk.split('\n'), text, {'--a', '--guard'})
        check(found == expected, f'A change {hunk!r} of a Program.cs touches {found}, expected {expected}.')
    check(program_switches.read_blocks(['class Other'], known) is None, 'A file without the Program class is no readable layout.')


# --- Test names ------------------------------------------------------------------------------------------------------
def names(folder: Path) -> None:
    (folder / 'names.txt').write_text('godot:x\n\nunity:Two\n')
    for texts, kind, expected in (   # several names of one kind stay several names, each once; every test of the kind wins
            (['unreal:A.One,unreal:A.Two'], 'unreal', ['A.One', 'A.Two']), (['dotnet:--a,godot:x', 'dotnet:--b,dotnet:--a'], 'dotnet', ['--a', '--b']),
            (['godot:x,godot:*,godot:y'], 'godot', ['*']), (['suite:unity,unity:One'], 'unity', ['*']), ([f"@{folder / 'names.txt'}"], 'unity', ['Two']),
            (['suite:shader-sdk,dotnet:--a'], 'dotnet', ['--a', '--shader-sdk'])):
        found = test_names.read_test_names(texts).tests.get(kind)
        check(found == expected, f'The names {texts} give the {kind} tests {found}, expected {expected}.')
    for text in ('nokind:x', 'godot', 'suite:'):
        with contextlib.suppress(ValueError):
            test_names.read_test_names([text])
            failures.append(f'{text} is accepted as a test name.')


def failed_names(work: Path) -> None:
    """The failed tests a suite's files name, and the cases where only the whole suite can be blamed."""
    os.environ['LIBERAFX_REQUIRE_NO_SKIPS'] = '1'

    def unreal(result: str, *more: str) -> str:
        return '\n'.join(['Found 2 automation tests', f'Test Completed. Result={{{result}}} Name={{x}} Path={{A.One}}', *more])
    for suite, file, text, expected in (
            ('dotnet-smoke', 'dotnet-results/summary.txt', '0 --good\n3 --bad timed out\n', ['dotnet:--bad']),
            ('dotnet-smoke', 'dotnet-results/summary.txt', '3 --bad\n1 --documentation-names\n', []),
            ('native-ctest', 'native/Testing/Temporary/LastTestsFailed.log', '3:abi_test\n12:vm_test\n', ['ctest:abi_test', 'ctest:vm_test']),
            ('godot', 'godot/results.json', '[{"Smoke": "a", "Result": "FAIL"}, {"Smoke": "a", "Result": "FAIL"}, {"Smoke": "b", "Result": "PASS"}]', ['godot:a']),
            ('unity', 'unity/results.json', '[{"Method": "A.Run", "Result": "FAIL"}]', ['unity:A.Run']),
            ('unity', 'unity/results.json', '[{"Method": "A.Run", "Result": "FAIL"}, {"Method": "(shader warm-up)", "Result": "FAIL"}]', []),
            ('unreal', 'ue-out/ue.log', unreal('Fail'), ['unreal:A.One']),
            ('unreal', 'ue-out/ue.log', unreal('Success', 'LIBERA-SKIP [A.Two] {argument:x} none', 'LIBERA-SKIP [A.Three] {two-step:read} later'), ['unreal:A.Two']),
            ('unreal', 'ue-out/ue.log', unreal('Fail', 'Test Started. Name={y} Path={A.Two}', 'Fatal error!'), ['unreal:A.One', 'unreal:A.Two']),
            ('unreal', 'ue-out/ue.log', unreal('Fail', 'Fatal error!'), []), ('packaging-verify', 'x', '', [])):
        path = work / file
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        found = test_names.failed_tests(suite, work, time.time() - 5)
        check(found == expected, f'The failed tests of {suite} with {text!r} are {found}, expected {expected}.')
        check(not test_names.failed_tests(suite, work, time.time() + 60), f'{suite}: a file of an earlier run names failed tests.')
        files.remove_tree(work)
    del os.environ['LIBERAFX_REQUIRE_NO_SKIPS']


# --- The command -----------------------------------------------------------------------------------------------------
def call(*arguments, command: tuple = (sys.executable, SELECT)) -> tuple[int, str]:
    done = subprocess.run([str(word) for word in (*command, *arguments)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
    return done.returncode, done.stdout.decode('utf-8', errors='replace').replace('\r\n', '\n')


def as_data(folder: Path) -> None:
    """#313: the local CI asks for the selection as data and hands the names back with --tests."""
    file = folder / 'selection.json'
    code, output = call('--paths', 'Core/tests/cmake/bake.cmake', '--selection-json', file)
    data = json.loads(file.read_text(encoding='utf-8')) if file.is_file() else {'suites': [], 'tests': {}, 'why': []}
    check(code == 0 and 'docs-links' in data['suites'] and set(graph.tests('bake', 'ctest')) <= set(data['tests'].get('ctest', []))
          and any('Core/tests/cmake/bake.cmake' in why['files'] for why in data['why']),
          f'--selection-json does not name the suites, the tests and the reason of a change to bake.cmake: {output}{data}')
    code, output = call('--tests', 'godot:signal_value_smoke,suite:docs-links', '--show-commands')
    check(code == 0 and re.findall(r'^  \[(.+?)\]', output, re.MULTILINE) == ['docs-links', 'fixtures-regen', 'godot'] and 'signal_value_smoke' in output,
          f'--tests godot:signal_value_smoke,suite:docs-links does not select exactly these:\n{output}')
    check(call('--tests', 'nokind:x')[0] == 1, '--tests accepts a name of an unknown kind.')
    check(call('--tests', 'suite:nosuite')[0] == 1, '--tests accepts an unknown suite.')
    # #305: --check fails when an entry of smokes.json / verifications.json is in no feature and not under "unassigned".
    other = folder / 'features.json'
    other.write_text(read('Tools/test-features.json').replace('"name": "draw_batching_timing_smoke"', '"name": "renamed_smoke"'), encoding='utf-8')
    code, output = call('--check', '--features-path', other)
    check(code == 1 and 'godot draw_batching_timing_smoke' in output and 'dotnet ' not in output.partition('under unassigned: ')[2],
          f'--check does not report a Godot smoke that no feature lists (exit {code}).\n{output}')
    text = json.loads(other.read_text(encoding='utf-8'))
    text['ownership']['required'].append('LICENSE')
    for feature in text['features']:
        if '--seed' in feature.get('tests', {}).get('dotnet', []):
            feature['tests']['dotnet'].remove('--seed')
    other.write_text(json.dumps(text), encoding='utf-8')
    code, output = call('--check', '--features-path', other)
    check(code == 1 and '\n  LICENSE' in output, f'--check does not report a file that belongs to no feature (exit {code}).\n{output}')
    check('dotnet --seed' in output, f'--check does not report a .NET test that no feature lists.\n{output}')
    check('godot draw_batching_timing_smoke' in output, f'--check does not report the engine test and the file together.\n{output}')


def smoke_packages() -> None:
    """#410: a package that a Godot smoke plays by name is in the smoke's files. Names in small letters are files that a smoke writes itself."""
    for name, smoke in json.loads(read('Plugins/Godot/Tests/smokes.json'))['smokes'].items():
        script = paths.REPOSITORY / f'Plugins/Godot/Tests/{name}.gd'
        text = script.read_text(encoding='utf-8') if script.is_file() else ''
        played = set(re.findall(r'"res://([A-Z]\w*)\.lfxp"', text))
        if '+ ".lfxp"' in text:
            played |= {sample for names in re.findall(r'for \w+ in \[([^\]]*)\]', text) for sample in re.findall(r'"([A-Z]\w*)"', names)}
        missing = played - {Path(file['to']).stem for file in smoke.get('files', [])}
        check(not missing, f'{name}.gd plays {sorted(missing)}, which smokes.json does not list in its files.')


def generated_code() -> None:
    """A change to any file that a --check of the suite generated-code reads runs that suite."""
    def runs_it(path: str, why: str) -> None:
        check('generated-code' in selection(path).selected, f'{path} does not select generated-code, but {why}.')

    layout = test_selection.load_script('Tools/Write-GpuLayout.py')
    for folder in layout.SCANNED:
        check((paths.REPOSITORY / folder).is_dir(), f'Tools/Write-GpuLayout.py scans {folder}, which is not there.')
        for suffix in layout.SUFFIXES:
            runs_it(f'{folder}/Some/New{suffix}', f'Tools/Write-GpuLayout.py scans {folder}')
    for path in ('Tools/Write-GpuLayout.py', 'Editor/Assets/Gpu/Layout.json', *layout.outputs()):
        runs_it(path, 'Tools/Write-GpuLayout.py --check depends on it')

    operations, opened, real = test_selection.load_script('Tools/Write-VmOperations.py'), set(), Path.read_text

    def noted(path: Path, *words, **more) -> str:
        opened.add(path.resolve().relative_to(paths.REPOSITORY).as_posix())
        return real(path, *words, **more)
    with mock.patch.object(Path, 'read_text', noted), mock.patch.object(sys, 'argv', ['Write-VmOperations.py', '--check']), contextlib.redirect_stderr(io.StringIO()):
        operations.main()  # its result is the suite's own matter
    check(len(opened) > 10, f'Tools/Write-VmOperations.py --check read only {sorted(opened)}.')
    for path in ('Tools/Write-VmOperations.py', 'Tools/liberatools/gpu_operators.py', *sorted(opened)):
        runs_it(path, 'Tools/Write-VmOperations.py --check depends on it')

    with mock.patch.object(Path, 'open', side_effect=AssertionError('reads() opens a file, but the local CI selects in a folder without it')):
        for script in (layout, operations):
            script.reads()
    check(not selection('docs/site/index.md').selected.count('generated-code'), 'A page of the manual selects generated-code.')
    unknown = Selection(paths.REPOSITORY, impact, graph, Request(paths=['Plugins/NewEngine/New.cs']))
    check(unknown.unmapped and {'generated-code', 'native-ctest', 'dotnet-smoke'} <= set(unknown.selected),
          f'A path that only generated-code reads does not select everything: {unknown.selected}.')


# Scripts with --check that no suite runs, and why.
NOT_IN_A_SUITE = {'Tools/Write-ThirdPartyNotices.py': 'needs the restored release projects; .github/workflows/build.yml runs it'}


def every_generator() -> None:
    """Every Tools/Write-*.py and Generate-*.py with --check is a step of generated-code or docs-links, and generated-code runs for what its scripts read."""
    suites = json.loads(read('Tools/test-impact.json'))['suites']
    steps = {name: {step['run'][1] for step in suites[name]['steps'] if step.get('run', [])[2:] == ['--check']} for name in ('generated-code', 'docs-links')}
    scripts = {f'Tools/{path.name}' for path in (*TOOLS.glob('Write-*.py'), *TOOLS.glob('Generate-*.py')) if re.search(r'["\']--check["\']', read(path))}
    missing = scripts - steps['generated-code'] - steps['docs-links']
    check(missing == set(NOT_IN_A_SUITE), f'--check of these scripts and the list NOT_IN_A_SUITE differ: {sorted(missing ^ set(NOT_IN_A_SUITE))}')
    known = {script for suite, script, _ in impact.readers if suite == 'generated-code'}
    check(steps['generated-code'] == known, f'These steps of generated-code have no reads(), so what they read does not select it: {sorted(steps["generated-code"] ^ known)}')
    for script in sorted(known):
        for path in (script, *test_selection.load_script(script).reads()):
            made_up = path.replace('**/*', 'Some/New').replace('**', 'New.bin')
            check('generated-code' in selection(made_up).selected, f'{made_up} does not select generated-code, but {script} --check reads it.')


def generated_shaders() -> None:
    """Every file that the Shader SDK writes selects the check that it is up to date, and that check runs before all others."""
    mark = 'AUTO-GENERATED by Libera Shader SDK'
    listed = subprocess.run(['git', 'grep', '-l', '-F', mark, '--', 'Plugins'], cwd=paths.REPOSITORY, capture_output=True, text=True, encoding='utf-8').stdout.split('\n')
    written = [path for path in listed if path]
    check(len(written) > 100, f'Only {len(written)} files of the engines hold the line "{mark}".')
    for path in written:
        check('shader-sdk' in selection(path).selected, f'{path} is written by the Shader SDK, but a change of it alone does not select shader-sdk: '
              'add it to the rule of the generated shaders in Tools/test-impact.json.')
    check(next(iter(impact.suites)) == 'shader-sdk', 'shader-sdk is not the first suite: a stale generated shader shows only after the .NET tests.')


def narrowed_files() -> None:
    """--check refuses a feature that owns a file of ownership.everything without a written reason: only the feature's tests ran
    for it then, and nobody noticed."""
    def lines(file: str, **more) -> list[str]:
        changed = copy.copy(graph)
        changed.features = {**graph.features, 'bake': {**graph.features['bake'], **more}}
        changed.paths = {**graph.paths, 'bake': test_selection.Globs([*graph.features['bake']['paths'], file])}
        return test_selection.check_ownership(paths.REPOSITORY, changed)[1]
    shared = 'Core/include/liberafx/CustomNodes.h'
    for glob in (shared, 'Core/include/liberafx/Custom*.h'):
        found = lines(glob)
        check(f'  {shared}: owned by bake' in found and found[-1].startswith('  '), f'--check does not refuse {glob} in a feature: {found}')
    check(f'  {shared}: owned by bake' in lines(shared, narrows={shared: ' '}), 'An empty reason is enough for --check.')
    check(lines(shared, narrows={shared: 'its tests are enough'})[-1].startswith('OK'), '--check refuses a file with a written reason.')
    check(f'  {shared}: bake gives a reason, but does not take it out' in lines('Core/none.h', narrows={shared: 'old'}), '--check keeps an old reason.')


def core_wrappers() -> None:
    """#647: a file through which Unreal compiles a Core source belongs where that source does, and the map does not name it."""
    place, source = 'Plugins/Unreal/LiberaRuntimeForUnreal/Source/LiberaRuntimeCore/Private', 'Core/Source/Gpu/LbGpuPayloadFluid.cpp'
    wrapper = f'{place}/Gpu/LbUnrealGpuPayloadFluid.cpp'
    check(len(graph.owners(source)) > 1 and graph.owners(wrapper) == graph.owners(source), f'{wrapper} belongs to {graph.owners(wrapper)}, its source to {graph.owners(source)}.')
    check(graph.shared_by_all(f'{place}/Package/LbUnrealJson.cpp') and not graph.shared_by_all(wrapper), 'A wrapper is not shared by all as its Core source is.')
    check(test_selection.owners_in({'old': test_selection.Globs([source])}, wrapper) == ['old'], 'A deleted wrapper is not found at the former owners of its source.')
    named = copy.copy(graph)
    named.written = {**graph.written, 'features': [*graph.written['features'], {**graph.features['bake'], 'paths': [wrapper]}]}
    good, lines = test_selection.check_ownership(paths.REPOSITORY, named)
    check(not good and f'  {wrapper}' in lines, f'--check accepts a feature that names {wrapper}: {lines}')


def names_of_gone_tests() -> None:
    """--check refuses a feature that names a test which no engine has: it looked like a test that runs (#602)."""
    for kind, name in (('godot', 'gone_smoke'), ('unity', 'LiberaFx.Unity.Editor.LiberaGoneVerification.Run'), ('unreal', 'Libera.Runtime.Gone')):
        changed = copy.copy(graph)
        bake = graph.features['bake']
        changed.features = {**graph.features, 'bake': {**bake, 'tests': {**bake['tests'], kind: [*bake['tests'].get(kind, []), name]}}}
        passed, lines = test_selection.check_ownership(paths.REPOSITORY, changed)
        check(not passed and any('do not exist' in line and f'{kind} {name}' in line for line in lines), f'--check does not refuse {name}: {lines}')


def questions() -> None:
    """--check refuses a question to the engines with an empty cell, without a reason to be written by hand, or in two features, and
    an engine test in no question (#602): that is how a test was forgotten in one engine."""
    shared = {'told'}
    def wrong(question: dict, name: str = 'q', **more) -> list[str]:
        return questions_of_graph.wrong_questions({'features': [{'id': 'a', 'questions': {'told': {}, name: question}, **more}]}, shared)
    full = {'godot': ['q_smoke'], 'unity': ['Q.Run'], 'unreal': ['Libera.Q'], 'byHand': 'its own editor'}
    check(not wrong(full), f'--check refuses a complete question: {wrong(full)}')
    hole = {key: value for key, value in full.items() if key != 'unity'}
    check(not wrong({**hole, 'without': {'unity': 'no decals'}}) and not wrong({**hole, 'open': {'unity': 'not yet'}}), '--check refuses a written reason.')
    for what, question in {'an empty cell': hole, 'an empty reason': {**hole, 'without': {'unity': ' '}}, 'a test and a reason': {**full, 'open': {'unity': 'x'}},
                           'no reason to be by hand': {key: value for key, value in full.items() if key != 'byHand'},
                           'an unknown word': {**full, 'uniti': []}, 'a shared test that is not there': {}}.items():
        check(len(wrong(question)) == 1, f'--check does not refuse {what}: {wrong(question)}')
    check(len(wrong(full, 'told')) == 1, '--check lets a question have a shared test and tests by hand.')
    check(len(wrong(full, alsoAsks=['gone'])) == 1 and len(wrong(full, smokeQuestions=['gone'])) == 1, '--check lets a feature name a question that is not there.')
    check(len(wrong(full, tests={'godot': ['q_smoke']})) == 1, '--check lets a feature list the tests of an engine beside its questions.')
    twice = [{'id': name, 'questions': {'told': {}}} for name in 'ab']
    check(len(questions_of_graph.wrong_questions({'features': twice}, shared)) == 1, '--check lets two features have one question.')
    check(len(questions_of_graph.wrong_questions({'features': []}, shared)) == 1, '--check does not miss a shared test in no feature.')
    changed = copy.copy(graph)
    lonely = next(name for name in graph.tests('finish', 'unreal') if name != questions_of_graph.SHARED_PLAYERS['unreal'])
    changed.features = {name: {**feature, 'tests': {**feature['tests'], 'unreal': [test for test in graph.tests(name, 'unreal') if test != lonely]}}
                        for name, feature in graph.features.items()}
    check(any(lonely in line and 'in no feature' in line for line in test_selection.check_ownership(paths.REPOSITORY, changed)[1]),
          f'--check does not miss {lonely} in no question.')


def system_scripts() -> None:
    """#315: --check refuses a tracked script for one system, wherever it is."""
    real = test_selection.git_paths

    def found(*more: str) -> tuple[bool, list[str]]:
        with mock.patch.object(test_selection, 'git_paths', lambda *words: [*real(*words), *more]):
            return test_selection.check_ownership(paths.REPOSITORY, graph)
    passed, lines = found()
    check(passed, f'--check does not pass here: {lines}')
    check(not found('x.cmd')[0], '--check passes with a script and no other gap.')
    new = ['Tools/New.ps1', 'docs/a/run.SH', 'x.cmd', '.agents/y.bat', 'Tools/Z.psm1', 'Plugins/Unreal/Install-LiberaRuntimeForUnreal.bat']
    passed, lines = found(*new, 'Tools/a.sh.txt', 'docs/ps1.md', 'Tools/bat')
    check(not passed and [line for line in lines if test_selection.SYSTEM_SCRIPT_NOTE in line] == [f'  {path} {test_selection.SYSTEM_SCRIPT_NOTE}' for path in new],
          f'--check does not refuse the scripts {new}: {lines}')


def files_without_a_rule() -> None:
    """--check refuses a tracked file that no rule of test-impact.json matches: a change of it ran every suite of every engine, and
    that was seen only by who wondered at the time it took."""
    real = test_selection.git_paths
    new = ['Editor/Services/NewFolder/New.cs', 'Converter/NewPart/New.cs', 'some/new.thing']
    with mock.patch.object(test_selection, 'git_paths', lambda *words: [*real(*words), *new, 'Editor/Services/Language/New.cs']):
        passed, lines = test_selection.check_ownership(paths.REPOSITORY, graph, impact)
    named = [line for line in lines if line.endswith(test_selection.NO_RULE_NOTE)]
    check(not passed and named == [f'  {path} {test_selection.NO_RULE_NOTE}' for path in new], f'--check does not name the files without a rule: {named}')
    completion = selection('Editor/Services/Language/Completion.cs')
    check(completion.selected == ['dotnet-smoke', 'fixture-review'], f'The completion of the editor selects {completion.selected}.')


# --- Runs of made-up suites ------------------------------------------------------------------------------------------
def python(code: str, **more) -> dict:
    return {'run': ['{python}', '-c', code], **more}


ENVIRONMENT = "import os; print('captures', bool(os.environ.get('LIBERAFX_TEST_CAPTURES')), 'strict', os.environ.get('LIBERAFX_REQUIRE_NO_SKIPS'))"
WAIT = "import json, os; open(os.environ['LIBERAFX_LOCK_WAIT_LOG'], 'a').write(''.join(json.dumps({'engine': name, 'waitSeconds': wait}) + '\\n' for name, wait in (('godot', 1.5), ('memory', 2.5))))"
SUITES = {
    'first': {'tier': 'A', 'title': 'first', 'setup': ['once'], 'steps': [python("print('first ran')"), python(WAIT)]},
    'second': {'tier': 'A', 'title': 'second', 'setup': ['once'], 'steps': [
        python("print('second ran')"), python("print('covered')", skipIfSelected='first'), {'manual': 'look at {work}'}]},
    'variables': {'tier': 'A', 'title': 'variables', 'steps': [
        python("import os; open(os.environ['LIBERAFX_DATA_ROOT'] + '/made', 'w'); print('é data', os.environ['X'], flush=True)",
               env={'LIBERAFX_DATA_ROOT': '{data}', 'X': '{ctestRegex}'}, expect=['{data}/made'], passPattern='^é data \\.$')]},
    'based': {'tier': 'A', 'title': 'based', 'setup': ['above', 'once'], 'steps': [python("print('based ran')")]},
    'skips': {'tier': 'A', 'title': 'skips', 'steps': [python("print('LIBERA-SKIP [part] {editor:7} not here'); import sys; sys.exit(77)")]},
    'skips-part': {'tier': 'A', 'title': 'skips a part', 'steps': [python("print('LIBERA-SKIP {gpu:x} not here')")]},
    'exits': {'tier': 'B', 'title': 'exits', 'steps': [python('import sys; sys.exit(3)')]},
    'says-fail': {'tier': 'B', 'title': 'says fail', 'steps': [python("print('x'); print('Result=Fail')", failPattern='^Result=Fail$')]},
    'says-nothing': {'tier': 'B', 'title': 'says nothing', 'steps': [python("print('almost done')", passPattern='^done$')]},
    'makes-nothing': {'tier': 'B', 'title': 'makes nothing', 'steps': [python("print('x')", expect=['{work}/nothing'])]},
    'no-program': {'tier': 'B', 'title': 'no program', 'steps': [{'run': ['liberafx-no-such-program']}]},
    'needs': {'tier': 'C', 'title': 'needs', 'requires': ['needed'], 'steps': [python("print('needs ran')")]},
    'engine-needs': {'tier': 'C', 'title': 'engine needs', 'engine': 'Godot', 'requires': ['needed'], 'steps': [python('')]},
    'needed': {'tier': 'B', 'title': 'needed', 'steps': [python("print('needed ran')")]},
    'engine': {'tier': 'C', 'title': 'engine', 'engine': 'Godot', 'steps': [python(ENVIRONMENT), {'run': ['{python}', '-c', "print('{godotExe}')"]}]},
    'side-a': {'tier': 'C', 'title': 'side a', 'parallel': True, 'setup': ['once'], 'steps': [python("print('side a ran')"), python(WAIT)]},
    'side-b': {'tier': 'C', 'title': 'side b', 'parallel': True, 'setup': ['once'], 'steps': [python("print('side b ran')")]},
    'godot': {'tier': 'C', 'title': 'fails beside others', 'parallel': True, 'steps': [
        python("import pathlib, sys; p = pathlib.Path('{work}/godot'); p.mkdir(exist_ok=True); "
               "(p / 'results.json').write_text('[{\"Smoke\": \"bad\", \"Result\": \"FAIL\"}]'); print('godot says why'); sys.exit(1)")]},
    'pair': {'tier': 'A', 'title': 'steps side by side', 'sideBySide': True, 'steps': [
        python("import pathlib, sys, time; print('long starts'); time.sleep(3); print('long ends'); sys.exit(1)"), python("print('short ran')"),
        python('import time; time.sleep(3)')]},
    'kept': {'tier': 'B', 'title': 'kept', 'kept': 'checkout', 'setup': ['once'], 'steps': [python("print('kept ran')")]},
    'kept-skips': {'tier': 'B', 'title': 'kept with a skip', 'kept': 'checkout', 'steps': [python("print('LIBERA-SKIP {gpu:x} none')")]},
    'kept-fails': {'tier': 'B', 'title': 'kept and red', 'kept': 'checkout', 'steps': [python('import sys; sys.exit(1)')]},
    'kept-a': {'tier': 'C', 'title': 'kept beside', 'parallel': True, 'kept': 'checkout', 'steps': [python("print('kept a ran')")]},
    'kept-alone': {'tier': 'B', 'title': 'kept, one part only alone', 'kept': 'checkout', 'steps': [python("print('0 --x parallel-only (failed in parallel)')")]},
    'side-slow': {'tier': 'C', 'title': 'side slow', 'parallel': True, 'steps': [python('import time; time.sleep(8)')]},
    'side-waits': {'tier': 'C', 'title': 'side waits', 'parallel': True, 'steps': [python('import time; time.sleep(100)')]}}


class Bench:
    def __init__(self, folder: Path):
        self.folder, self.work = folder, folder / 'work'
        self.map = folder / 'map.json'
        (folder / 'paths.json').write_text('{"GodotExe": "from the machine", "Unknown": "x"}')
        os.environ['LIBERAFX_LOCAL_TEST_PATHS'] = str(folder / 'paths.json')
        os.environ['LIBERAFX_KEPT_RESULTS_FOLDER'] = str(folder / 'kept')
        os.environ.pop('LIBERAFX_KEPT_RESULTS', None)

    def run(self, suites: str, *arguments) -> tuple[int, str, dict[str, dict], dict]:
        """A --run whose changed file selects the suites. Gives the exit code, the output, the rows and the failed tests."""
        tiers = [{'id': tier, 'name': tier} for tier in 'ABC']
        self.map.write_text(json.dumps({'tiers': tiers, 'setup': {'once': {'title': 'once', 'steps': [python("print('setup ran')")]},
                                                                          'above': {'title': 'above', 'requires': ['once'], 'steps': [python("print('above ran')")]}}, 'suites': SUITES,
                                        'rules': [
            {'name': 'All', 'globs': ['**'], 'suites': suites.split()}, {'name': 'Not this file', 'globs': ['*'], 'exclude': ['readme.*'], 'suites': ['exits']}]}),
            encoding='utf-8')
        for file in self.work.glob('test-timing*.json'):
            file.unlink()
        code, output = call('--run', '--map-path', self.map, '--work-root', self.work, '--paths', 'README.md', *arguments)
        reports = sorted(self.work.glob('test-timing*.json'), key=lambda file: len(file.name))
        report = json.loads(reports[0].read_text(encoding='utf-8')) if reports else {'suites': [], 'failedTests': {}}
        check(not reports or re.fullmatch('[0-9a-f]{40}', report['commit']), f"The timing file names the commit {report.get('commit')}.")
        return code, output, {row['Suite']: row for row in report['suites']}, report['failedTests']

    def expect(self, suites: str, arguments: str, code: int, rows: str, *texts: str) -> tuple[str, dict[str, dict], dict]:
        """rows: "suite=STATUS ..."; a text with a leading - must not be in the output."""
        found_code, output, found, failed = self.run(suites, *arguments.split())
        shown = ' '.join(f"{suite}={row['Status']}" for suite, row in found.items())
        wrong = [text for text in texts if (text.removeprefix('-') in output) == text.startswith('-')]
        check(found_code == code and shown == rows and not wrong,
              f'A run of "{suites}" {arguments}: exit {found_code} (expected {code}), rows "{shown}" (expected "{rows}"), wrong texts {wrong}\n{output}')
        return output, found, failed


def runs(folder: Path) -> None:
    bench = Bench(folder)
    output, rows, _ = bench.expect('first second variables', '', 0, 'first=PASS second=PASS variables=PASS', 'first ran', 'second ran', '-\ncovered', 'é data .',
                                   '[second] look at')
    check(output.count('\nsetup ran') == 1, f'The setup two suites share ran {output.count(chr(10) + "setup ran")} times.')
    check(rows.get('first', {}).get('LockWait') == 1.5 and rows['first']['MemoryWait'] == 2.5 and '1.5s waiting for engine locks, 2.5s waiting for memory' in output and rows.get('second', {}).get('LockWait') == 0, f'The waits of each suite: {rows}')
    # #430: a setup that needs another one comes after it, however the suite names them, and each runs once.
    output, _, _ = bench.expect('based', '', 0, 'based=PASS', 'based ran')
    check(output.count('\nsetup ran') == output.count('\nabove ran') == 1 and output.index('\nsetup ran') < output.index('\nabove ran'), f'The setup below another one:\n{output}')
    real = test_selection.setup_order(impact.setup, ['dotnet-bin'])
    check(real == ['native-library', 'dotnet-bin'] and impact.suites['fixtures-regen']['steps'][0]['env'].get('LiberaFxNative') == '{native}' and '{native' not in json.dumps(impact.suites['gpu-core']) and 'gpu-core' in Selection(paths.REPOSITORY, impact, graph, Request(paths=['Core/Source/Vm/a.cpp'])).selected,
          f'The .NET program gets the library built just before it, and gpu-core runs one with the flags of the shipped one for every change of Core: {real}')
    # Many projects side by side that all ask whether CMake must run again write one stamp: "Cannot restore timestamp".
    for name, part in impact.setup.items():
        steps = [step['run'] for step in part['steps']]
        check(not any('--parallel' in step for step in steps) or any('-DCMAKE_SUPPRESS_REGENERATION=ON' in step for step in steps),
              f'The setup {name} builds side by side, but every project asks by itself whether CMake must run again.')
    # #305: --only-suite runs every named suite and nothing else, and refuses a name it does not know.
    bench.expect('', '--only-suite first,second', 0, 'first=PASS second=PASS', 'first ran', 'second ran')
    bench.expect('first', '--only-suite second', 0, 'second=PASS', '-first ran', '\ncovered')
    bench.expect('', '--only-suite first,nonsense', 1, '', 'Unknown suite in --only-suite: nonsense', '-first ran')
    bench.expect('', '--only-suite engine', 1, 'engine=SKIP', 'engine did not run')
    bench.expect('', '', 0, '', 'Nothing to run: no suite covers the changed paths (README.md)')
    bench.expect('engine', '--engines None', 1, '', 'FAIL: nothing ran (--engines leaves out engine)')
    bench.expect('engine', '', 1, 'engine=SKIP', 'nothing ran: every selected suite was skipped')
    # A suite that finds nothing it can check is skipped by name, and a run of nothing else fails; one that skipped a part says so.
    _, rows, _ = bench.expect('first skips skips-part', '', 0, 'first=PASS skips=SKIP skips-part=PASS')
    check([rows[name]['Detail'] for name in ('skips', 'skips-part')] == ['skipped: part {editor:7}', 'skipped: skips-part {gpu:x}'], f'The skips in the last table: {rows}')
    bench.expect('skips', '', 1, 'skips=SKIP', 'nothing ran: every selected suite was skipped')
    # #597: a green result is taken over while the checkout is as it was. A suite with a skip and a red one always run.
    _, rows, _ = bench.expect('kept kept-skips', '', 0, 'kept=PASS kept-skips=PASS', 'kept ran', 'setup ran', '[kept-skips] Not kept: it skipped a check')
    _, rows, _ = bench.expect('kept kept-skips', '', 0, 'kept=PASS kept-skips=PASS', '-kept ran', '-setup ran', '[kept] Not run, kept: green on commit', 'LIBERA-SKIP {gpu:x}')
    check(rows.get('kept', {}).get('Detail', '').startswith('kept: green on commit ') and not rows['kept-skips']['Detail'].startswith('kept:'), f'The last table says what was taken over: {rows}')
    bench.expect('kept', '--all-fresh', 0, 'kept=PASS', 'kept ran')
    code, output, _, _ = bench.run('kept-a side-b')   # they end in any order
    check(code == 0 and '[kept-a] kept beside (in parallel' in output, f'A kept suite beside another one runs the first time:\n{output}')
    bench.expect('kept-a side-b', '', 0, 'kept-a=PASS side-b=PASS', '-[kept-a] kept beside (in parallel', '[side-b] side b (in parallel')
    for _ in range(2):
        bench.expect('kept-fails', '', 1, 'kept-fails=FAIL', 'exited with 1')
    for _ in range(2):
        bench.expect('kept-alone', '', 0, 'kept-alone=PASS', '[kept-alone] Not kept: a part of it passed only at the second attempt')
    os.environ['LIBERAFX_KEPT_RESULTS'] = 'off'
    bench.expect('kept', '', 0, 'kept=PASS', 'kept ran')
    del os.environ['LIBERAFX_KEPT_RESULTS']
    for name, suite in impact.suites.items():
        check(suite.get('kept', 'checkout') == 'checkout' and ('stages' not in suite or f"{{{suite['stages']}}}" in json.dumps(suite['steps'])), f'{name}: "kept" is "checkout", and a suite gets the project that it stages.')
    # Every way a step can fail; the run stops there.
    for suite, text in (('exits', 'exited with 3'), ('says-fail', 'output matched failure pattern ^Result=Fail$'), ('says-nothing', 'output did not report success'),
                        ('makes-nothing', 'expected output is missing'), ('no-program', 'did not start')):
        _, rows, _ = bench.expect(f'first {suite} side-a', '', 1, f'first=PASS {suite}=FAIL', text, 'Stopped at the first failure.', '-side a ran')
        check(text in rows.get(suite, {}).get('Detail', ''), f'{suite}: the detail is {rows.get(suite)}')
    # Required suites run first, and only for a suite that runs.
    output, _, _ = bench.expect('needs', '', 0, 'needed=PASS needs=PASS', 'needed ran', 'needs ran')
    check(output.index('\nneeded ran') < output.index('\nneeds ran'), 'A required suite runs after the one that needs it.')
    bench.expect('first engine-needs', '', 0, 'first=PASS needed=SKIP engine-needs=SKIP', 'only required by suites that will not run')
    # Engine runs: the go-ahead, the captures, no silent skips, and the machine's paths.
    bench.expect('engine', '--include-engines', 0, 'engine=PASS', 'captures True strict 1', 'from the machine', '(none saved)')
    bench.expect('engine', '--include-engines --no-captures', 0, 'engine=PASS', 'captures False strict 1')
    bench.expect('engine', '--include-engines --godot-exe given', 0, 'engine=PASS', 'given', '-\nfrom the machine')
    (folder / 'paths.json').write_text('{}')
    bench.expect('first engine', '--include-engines', 1, '', 'Cannot run: missing godotExe (pass --godot-exe)', '-first ran')


def side_by_side(folder: Path) -> None:
    """The shared setup runs once in the parent, each suite in a child of its own."""
    bench = Bench(folder)
    code, output, rows, _ = bench.run('first side-a side-b')
    logs = {suite: (bench.work / f'logs/{suite}.log').read_text(encoding='utf-8') for suite in ('side-a', 'side-b')}
    check(code == 0 and [row['Status'] for row in rows.values()] == ['PASS'] * 3 and set(rows) == {'first', 'side-a', 'side-b'} and output.count('\nsetup ran') == 1
          and 'side a ran' in logs['side-a'] and 'side b ran' in logs['side-b'] and 'setup ran' not in ''.join(logs.values()) and (rows['side-a']['LockWait'], rows['side-a']['MemoryWait']) == (1.5, 2.5),
          f'Two suites side by side: exit {code}, {rows}\n{output}')
    bench.expect('side-a side-b', '--serial-engines', 0, 'side-a=PASS side-b=PASS', '\nside a ran')
    # Steps side by side: all run although one fails, each one's output stays together.
    output, rows, _ = bench.expect('pair', '', 1, 'pair=FAIL', 'long starts\nlong ends\n', 'short ran')
    check('exited with 1' in rows['pair']['Detail'] and output.index('short ran') < output.index('long starts'),   # one by one, the long one would come first
          f'Steps side by side: {rows}\n{output}')
    # One fails: its failed tests are named, the one that holds no lock yet is stopped.
    begin = time.monotonic()
    code, output, rows, failed = bench.run('first godot side-waits')
    check(code == 1 and failed == {'godot': ['godot:bad']} and '      godot says why' in output and 'cancelled' in rows.get('side-waits', {}).get('Detail', '')
          and rows.get('godot', {}).get('Status') == 'FAIL' and time.monotonic() - begin < 60, f'A failure beside others: exit {code}, {rows}, {failed}\n{output}')
    # The local CI wants the faults of all engines from one run, and each result as it comes.
    os.environ['LIBERAFX_KEEP_ENGINES'] = '1'
    try:
        code, output, rows, failed = bench.run('first godot side-slow')
    finally:
        del os.environ['LIBERAFX_KEEP_ENGINES']
    told = [json.loads(line) for line in (bench.work / 'progress.jsonl').read_text(encoding='utf-8').splitlines()]
    check(code == 1 and rows['side-slow']['Status'] == 'PASS' and [(row['Suite'], row['Status'], row['Failed']) for row in told]
          == [('first', 'PASS', []), ('godot', 'FAIL', ['godot:bad']), ('side-slow', 'PASS', [])], f'The others go on: exit {code}, {rows}, {told}\n{output}')


def unread_arguments(runner: str, sources: str) -> list[str]:
    """The names in FIXTURES of run-ue-tests.py that the sources do not have as a whole word."""
    table = re.search(r'^FIXTURES = \{\n(.*?)^\}', runner, re.M | re.S)
    names = re.findall(r"^    '(\w+)':", table[1], re.M) if table else []
    check(bool(names), 'run-ue-tests.py has no FIXTURES that can be read.')
    words = set(re.findall(r'\bLibera\w+', sources))
    return [name for name in names if name not in words]


def fixture_arguments() -> None:
    """#635: when a test of Unreal goes, its fixture argument goes too."""
    runner = read('.agents/skills/liberafx-local-test-suites/scripts/run-ue-tests.py')
    sources = '\n'.join(read(path) for path in test_selection.git_paths(paths.REPOSITORY, 'ls-files', '--', 'Plugins/Unreal') if path.endswith(('.cpp', '.h', '.inl')))
    unread = unread_arguments(runner, sources)
    check(not unread, f'run-ue-tests.py passes {unread}, which no source of the Unreal plugins reads: take them out of FIXTURES.')
    found = unread_arguments("FIXTURES = {\n    'LiberaA': 'a',\n    'LiberaB': 'b',\n}\n", 'TEXT("LiberaA=") TEXT("LiberaBs=")')
    check(found == ['LiberaB'], f'An argument that nobody reads is not found: {found}')


def main() -> int:
    registered, labelled = registrations()
    steps_select_their_suite()
    with tempfile.TemporaryDirectory() as folder:
        fixtures_select_their_readers(Path(folder))
    selected(registered, labelled)
    named_suites(labelled)
    switch_blocks()
    generated_code()
    every_generator()
    generated_shaders()
    narrowed_files()
    core_wrappers()
    names_of_gone_tests()
    questions()
    system_scripts()
    files_without_a_rule()
    smoke_packages()
    history()
    fixture_arguments()
    with tempfile.TemporaryDirectory(prefix='liberafx-selection-') as scratch:
        root = Path(scratch)
        # Nothing is built here, so no need to wait for the machine's locks or to run under those of the run that started this.
        os.environ['LIBERAFX_LOCK_DIR'] = str(root / 'locks')
        for name in [name for name in os.environ if name.startswith('LIBERAFX_ENGINE_LOCK_OWNER_') or name in ('LIBERAFX_LOCK_WAIT_LOG', 'LIBERAFX_REQUIRE_NO_SKIPS', 'LIBERAFX_TEST_CAPTURES')]:
            del os.environ[name]
        without_a_list(root)
        spread(root)
        names(root)
        failed_names(root / 'failed')
        as_data(root)
        for case in (runs, side_by_side):
            (root / case.__name__).mkdir()
            case(root / case.__name__)
    for failure in failures:
        print(f'FAIL: {failure}')
    if not failures:
        print(f'OK: {len(registered)} native tests registered per feature ({len(labelled)} labelled fixture); what one change selects, and runs of made-up suites.')
    return 1 if failures else 0


if __name__ == '__main__':
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    sys.exit(main())
