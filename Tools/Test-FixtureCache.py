"""Checks that kept fixtures are never stale (Tools/liberatools/fixture_cache.py and the "keep" suites of suite_run.py).

  python Tools/Test-FixtureCache.py            seconds: small throw-away repositories, no build
  python Tools/Test-FixtureCache.py --prove <folder>
      minutes: makes the real fixtures in the new folder <folder>, from HEAD and from HEAD without every file that the key
      leaves out, and compares them. Run it after a change of NOT_READ, READ_ANYWAY or REVIEWED."""
import argparse
import concurrent.futures
import contextlib
import functools
import io
import json
import os
import re
import subprocess
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from liberatools import engine_run, files, fixture_cache, paths, suite_run

PARTS = 4   # of the longest scenario
TOOLS = {'tool:test': '1'}
FILES = {
    '.gitignore': 'obj/\n*.user\nlocal.props\n', 'Core/Source/Math.cpp': 'core 1', 'Core/CMakeLists.txt': 'cmake 1', 'Converter/Cpu/Lowering.cs': 'converter 1',
    'Tests/Fixtures.cs': 'fixture source 1', 'Tests/Tests.csproj': '<Compile Include="..\\Plugins\\Unity\\Shared.cs" />\n<Compile Include="..\\Plugins\\Unity\\More\\**\\*.cs" />',
    'Plugins/Unity/Shared.cs': 'shared 1', 'Plugins/Unity/More/Deep/Other.cs': 'other 1', 'Plugins/Unity/Editor/Window.cs': 'window 1', 'Plugins/Unreal/Source/Actor.cpp': 'actor 1',
    'Plugins/Godot/Tests/clock.lfxproj': 'clock 1', 'Core/tests/MathTests.cpp': 'test 1', 'docs/design/note.md': 'note 1', 'docs/site/page.md': 'page 1',
    '.agents/skills/liberafx-local-test-suites/scripts/regen-fixtures.py': 'producer 1', 'Tools/Other.py': 'other 1'}
# A changed one of these gives new fixtures ...
READ = ['Core/Source/Math.cpp', 'Core/CMakeLists.txt', 'Converter/Cpu/Lowering.cs', 'Tests/Fixtures.cs', 'Tests/Tests.csproj', 'Plugins/Unity/Shared.cs',
        'Plugins/Unity/More/Deep/Other.cs', 'Plugins/Godot/Tests/clock.lfxproj', 'docs/site/page.md',
        '.agents/skills/liberafx-local-test-suites/scripts/regen-fixtures.py']
# ... and of these does not.
NOT_READ = ['Plugins/Unity/Editor/Window.cs', 'Plugins/Unreal/Source/Actor.cpp', 'Core/tests/MathTests.cpp', 'docs/design/note.md', 'Tools/Other.py']
# The stand-in for the build and the writers: everything they read, in one file.
MAKE = ("import pathlib, sys; out = pathlib.Path(sys.argv[1]); out.mkdir(exist_ok=True); pathlib.Path('../made').open('a').write('x'); "
        f"(out / 'all.txt').write_text('|'.join(pathlib.Path(name).read_text() for name in {READ!r})); (out / 'second.txt').write_text('2')")


def reads() -> list[str]:
    """What the checks read, as globs of Tools/test-impact.json: a new line of any of this C# can name a folder that no fixture is made from
    (fixture_cache._check_reviewed). On 2027-01-01 one in Tests/ShaderSdkTests.cs was red in the landing run only."""
    return ['Tools/liberatools/fixture_cache.py', 'Tools/liberatools/suite_run.py', fixture_cache.PRODUCER,
            *(f'{folder}/**/*.cs' for folder in ('Converter', 'Editor', 'SDK', 'Tests'))]


def check(condition: object, what: str) -> None:
    if not condition:
        raise AssertionError(f'expected: {what}')


class World:
    def __init__(self, folder: Path):
        self.folder, self.repo, self.work = folder, folder / 'repo', folder / 'work'
        for path, text in FILES.items():
            self.write(path, text)
        self.git('init', '-q')
        self.git('add', '-A')
        self.commit()

    def git(self, *arguments: str) -> None:
        subprocess.run(['git', '-C', str(self.repo), '-c', 'user.name=Test', '-c', 'user.email=test@example.invalid', '-c', 'core.autocrlf=false', *arguments],
                       check=True, capture_output=True)

    def write(self, path: str, text: str) -> None:
        (self.repo / path).parent.mkdir(parents=True, exist_ok=True)
        (self.repo / path).write_text(text, encoding='utf-8')

    def commit(self) -> None:
        self.git('commit', '-qam', 'change')

    def key(self, *commands: str, **tools: str) -> str:
        return fixture_cache.find_inputs(self.repo, list(commands), TOOLS | tools).key

    def refused(self, reason: str) -> None:
        try:
            self.key()
        except fixture_cache.Unknown as error:
            check(reason in str(error), f'no key because of "{reason}", not: {error}')
        else:
            raise AssertionError(f'expected: no key ({reason})')

    def run(self, code: str = MAKE) -> tuple[str, str, bool]:
        """One run of a "keep" suite as Select-Tests does it. Gives the made file, the output, and whether it was made in this run."""
        suites = {'make': {'title': 'make', 'keep': True, 'steps': [{'run': [sys.executable, '-c', code, '{fixtures}'], 'expect': ['{fixtures}/all.txt']}]}}
        selection = SimpleNamespace(repository=self.repo, impact=SimpleNamespace(suites=suites, setup={}), selected=['make'], scope={}, direct=['make'], required_by={},
                                    request=SimpleNamespace(only_suites=[]))
        values = {'work': str(self.work), 'fixtures': str(self.work / 'fixtures'), 'nativeBuild': str(self.work / 'native')}
        self.work.mkdir(exist_ok=True)
        before, output = self.made(), io.StringIO()
        with contextlib.redirect_stdout(output):
            passed = suite_run.SuiteRun(selection, values, suite_run.Options()).suite('make')
        file = self.work / 'fixtures/all.txt'
        return file.read_text() if passed else 'FAILED', output.getvalue(), self.made() > before

    def made(self) -> int:
        return len((self.folder / 'made').read_text()) if (self.folder / 'made').exists() else 0


def fixtures_of_a_second_attempt_are_not_kept(world: World) -> None:
    code = f"{MAKE}; print({fixture_cache.SECOND_ATTEMPT + '--a a (exit 1)'!r})"
    text, output, made = world.run(code)
    check(made and text != 'FAILED' and 'Not kept: a step passed only at the second attempt' in output, f'the run says so: {output}')
    check(world.run(code)[2], 'the next run makes them again, so that nobody takes them without the word about the failure')


def a_changed_input_gives_new_fixtures(world: World, part: int) -> None:
    """One of PARTS parts: every changed file takes several runs."""
    first, output, made = world.run()
    check(made and 'none are kept yet' in output, f'the first run makes them: {output}')
    again, output, made = world.run()
    check(not made and again == first and 'Took the kept fixtures' in output, f'the same inputs: taken: {output}')
    for path in READ[part::PARTS]:
        old = FILES[path]
        new = old.replace('1', '2') if '1' in old else old + '\n<!-- 2 -->'
        world.write(path, new)   # not committed yet
        text, output, made = world.run()
        check(made and text != first and new in text and path in output, f'a changed {path} gives new fixtures, and the output says why: {output}')
        world.commit()
        check(world.run()[0] == text, f'{path} committed: the new fixtures')
        world.write(path, old)
        world.commit()
        text, output, made = world.run()
        check(not made and text == first, f'back to the old {path} (another branch): the old fixtures, not made again: {output}')
    for path in NOT_READ[part::PARTS]:
        world.write(path, 'changed')
        check(not world.run()[2], f'a changed {path} makes nothing')
        world.commit()
        check(not world.run()[2], f'a committed {path} makes nothing')


def everything_else_in_the_key(world: World) -> None:
    first = world.key('step')
    check(first == world.key('step'), 'the same key twice')
    check(len({first, world.key('other step'), world.key('step', **{'tool:test': '2'})}) == 3, 'the commands and the tools are in the key')
    os.environ['LIBERAFX_SOME_SWITCH'] = '1'
    check(world.key('step') != first, 'a variable of the programs is in the key')
    del os.environ['LIBERAFX_SOME_SWITCH']
    world.write('Tests/obj/x.cs', 'built')
    check(world.key('step') == first, 'build output is no input')
    for path in ('Core/Source/New.cpp', 'Tests/Tests.csproj.user', 'local.props'):   # unknown to git, ignored by git
        world.write(path, 'new')
        check(world.key('step') != first, f'{path} is an input')
        (world.repo / path).unlink()
    (world.repo / 'Core/Source/Math.cpp').unlink()
    check(world.key('step') != first, 'a deleted file is a change')
    world.write('Core/Source/Math.cpp', FILES['Core/Source/Math.cpp'])
    above = world.folder / 'Directory.Build.props'
    above.write_text('<Project />')
    check(world.key('step') != first, 'MSBuild files above the checkout are inputs')
    above.unlink()
    check(world.key('step') == first, 'and everything back gives the first key')


def what_is_unknown_gives_no_key(world: World) -> None:
    world.write('Tests/Reader.cs', '// "Plugins" is only a comment\nvar text = File.ReadAllText(Path.Combine(root, "Plugins", "Unreal", "Actor.cpp"));')
    world.refused('Tests/Reader.cs names a folder')
    first = world.run()
    check(first[2] and world.run()[2] and 'made and not kept' in first[1], 'without a key every run makes them')
    world.write('Tests/Reader.cs', '// "Plugins/Unreal" is only a comment')
    world.key()
    producer = '.agents/skills/liberafx-local-test-suites/scripts/regen-fixtures.py'
    world.write(producer, "steps.add(Step('new', [program, str(repo / 'Plugins/Unreal/x')]))\n" * (fixture_cache.REVIEWED[producer] + 1))
    world.refused('regen-fixtures.py names a folder')
    world.write(producer, FILES[producer])
    world.write('Tests/Tests.csproj', '<Compile Include="..\\Plugins\\$(Engine)\\*.cs" />')
    world.refused('names ..')
    world.write('Tests/Tests.csproj', FILES['Tests/Tests.csproj'])
    world.git('update-index', '--assume-unchanged', 'Core/Source/Math.cpp')
    world.refused('git does not watch Core/Source/Math.cpp')
    world.git('update-index', '--no-assume-unchanged', 'Core/Source/Math.cpp')
    world.key()
    files.remove_tree(world.repo / '.git')
    os.environ['GIT_CEILING_DIRECTORIES'] = str(world.folder)
    world.refused('git')


def damaged_and_half_made(world: World) -> None:
    first = world.run()[0]
    entry = next((world.work / 'fixture-cache').iterdir()) / 'files'
    for damage in (lambda: (entry / 'all.txt').write_text('damaged'), lambda: (entry / 'second.txt').unlink(), lambda: (entry / 'more.txt').write_text('more')):
        damage()
        text, _, made = world.run()
        check(made and text == first, 'a damaged entry is made again')
    (world.work / 'fixtures/all.txt').write_text('an engine wrote here')
    (world.work / 'fixtures/more.txt').write_text('and here')
    text, _, made = world.run()
    check(not made and text == first and not (world.work / 'fixtures/more.txt').exists(), 'the folder is a fresh copy in every run')
    world.write('Core/Source/Math.cpp', 'core 3')
    check(world.run(MAKE + '; sys.exit(1)')[0] == 'FAILED' and world.run()[2], 'fixtures of a failed run are not kept')
    world.write('Core/Source/Math.cpp', 'core 4')
    moving = MAKE + "; pathlib.Path('Core/Source/Math.cpp').write_text('core 5')"
    check('Not kept: an input changed' in world.run(moving)[1], 'an input that changes meanwhile')
    text, _, made = world.run()
    check(made and 'core 5' in text, 'then the next run makes them')
    for number in range(fixture_cache.KEPT + 2):
        world.write('Core/Source/Math.cpp', f'core number {number}')
        world.run()
    check(len(list((world.work / 'fixture-cache').iterdir())) == fixture_cache.KEPT, 'old ones are removed')


def two_runs_are_compared_byte_for_byte(world: World) -> None:
    one, other = world.folder / 'one', world.folder / 'other'
    for folder in (one, other):
        (folder / 'a').mkdir(parents=True)
        (folder / 'a/same.json').write_text('same')
        (folder / 'a/id.json').write_text('1')
    check(fixture_cache.differences(one, other, ['a']) == [], 'the same files')
    (other / 'a/id.json').write_text('2')
    (other / 'a/more.json').write_text('more')
    check(fixture_cache.differences(one, other, ['a']) == ['a/id.json', 'a/more.json'], 'other content and a file that only one run wrote')
    check(fixture_cache.differences(one, other, ['b']), 'writers that wrote nothing prove nothing')


def a_native_folder_of_other_sources(world: World) -> None:
    selection = SimpleNamespace(repository=world.repo, impact=SimpleNamespace(suites={}, setup={}), selected=[], scope={})
    own, passed_in, core = world.folder / 'own', world.folder / 'passed-in', world.repo / 'Core'
    moved, other = world.repo / 'Runtime', world.folder / 'other/Core'
    # work folder, native folder, the sources it was made for -> what happens to it
    cases = [(own, own / 'native', core, 'stays'), (own, own / 'native', moved, 'goes'), (own, own / 'native', other, 'goes'),
             (passed_in, passed_in / 'native', core, 'stays'), (passed_in, passed_in / 'native', moved, 'goes'), (passed_in, passed_in / 'native', other, 'stops the run'),
             (own, passed_in / 'native', moved, 'stops the run'), (own, passed_in / 'native', other, 'stops the run')]
    with mock.patch.object(suite_run, 'default_work_root', lambda *_, **__: own):
        for work, native, source, wanted in cases:
            run = suite_run.SuiteRun(selection, {'work': str(work), 'nativeBuild': str(native)}, suite_run.Options())
            cache = native / 'CMakeCache.txt'
            cache.parent.mkdir(parents=True, exist_ok=True)
            cache.write_text(f'A:STRING=1\nCMAKE_HOME_DIRECTORY:INTERNAL={source.as_posix()}\n')
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    run.remove_foreign_build()
                happened = 'stays' if cache.exists() else 'goes'
            except suite_run.StepFailed as error:
                happened = 'stops the run' if cache.exists() and 'not deleted' in str(error) else f'stops without the folder: {error}'
            check(happened == wanted, f'work {work.name}, native folder in {native.parent.name}, made for {source}: it {wanted}, not: {happened}')


def this_repository(_: World) -> None:
    """Every place where the real sources name a folder outside the key was looked at (REVIEWED), so the CI can keep its fixtures."""
    found = fixture_cache.repository_files(paths.REPOSITORY)
    for path in ('Plugins/Unity/Runtime/Renderer/Sprite/LiberaFxParticleSpriteAnimation.cs', 'Tools/Packaging/Native/LiberaFxNative.targets',
                 'Core/CMakeLists.txt', 'Tests/Program.cs', '.agents/skills/liberafx-local-test-suites/scripts/regen-fixtures.py'):
        check(path in found, f'{path} is an input')
    for pattern in fixture_cache.READ_ANYWAY:
        check(any(fixture_cache._pattern(pattern).fullmatch(path) for path in found), f'READ_ANYWAY names files that exist: {pattern}')
    commands = json.loads((paths.REPOSITORY / 'Tools/test-impact.json').read_text(encoding='utf-8'))
    check([name for name, suite in commands['suites'].items() if suite.get('keep')] == ['fixtures-regen'], 'only the fixtures are kept')


SCENARIOS = [*(functools.partial(a_changed_input_gives_new_fixtures, part=part) for part in range(PARTS)), damaged_and_half_made, fixtures_of_a_second_attempt_are_not_kept, everything_else_in_the_key, what_is_unknown_gives_no_key,
             two_runs_are_compared_byte_for_byte, a_native_folder_of_other_sources, this_repository]


# --- The proof with the real fixtures -------------------------------------------------------------------------------------
def prove(folder: Path) -> int:
    """All checkouts take turns at one path and one work folder. Two normal runs must write the same bytes, and so must one without the
    left-out files. A writer that misses a file fails."""
    repo, work = folder / 'checkout', folder / 'work'
    subprocess.run(['git', '-C', str(paths.REPOSITORY), 'worktree', 'add', '--quiet', '--detach', str(repo), 'HEAD'], check=True)
    made = []
    try:
        for name in ('whole', 'again', 'without'):
            if name == 'without':
                inputs = fixture_cache.repository_files(repo)
                runs_the_build = ('Tools/Select-Tests.py', 'Tools/test-impact.json', 'Tools/test-features.json')
                left_out = [path for path in fixture_cache._git(repo, 'ls-files', '-z') if path not in inputs and path not in runs_the_build]
                for path in left_out:
                    (repo / path).unlink()
                print(f'Without {len(left_out)} files, such as {", ".join(left_out[::len(left_out) // 5])}', flush=True)
            with open(folder / f'{name}.log', 'wb') as log:
                subprocess.run([sys.executable, str(repo / 'Tools/Select-Tests.py'), '--run', '--only-suite', 'fixtures-regen', '--engines', 'None', '--work-root', str(work)],
                               check=True, cwd=repo, env=engine_run.environment({'LIBERAFX_FIXTURE_CACHE': 'off'}), stdout=log, stderr=subprocess.STDOUT)
            made.append({path: value for path, value in fixture_cache.Cache._content(work / 'fixtures').items() if not path.startswith('_logs/')})
    finally:
        subprocess.run(['git', '-C', str(paths.REPOSITORY), 'worktree', 'remove', '--force', str(repo)], check=False)
    whole, again, without = made
    unsteady, missed = (sorted(path for path in whole.keys() | other.keys() if whole.get(path) != other.get(path)) for other in (again, without))
    print(f'{len(whole)} fixtures; {len(unsteady)} not the same in two runs, {len(missed)} different without the left-out files'
          + ''.join(f'\n  {path}' for path in sorted({*unsteady, *missed})))
    return 1 if unsteady or missed or not whole else 0


def play(scenario: Callable[[World], None]) -> str:
    """In a process of its own, because scenarios set variables. Gives what went wrong."""
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        try:
            scenario(World(Path(folder).resolve()))
        except Exception as error:
            return f'{type(error).__name__}: {error}'
    return ''


def main() -> int:
    # The final run before main sets this for its own fixtures (LIBERAFX_FIXTURE_CACHE=off); the cases here switch it themselves.
    os.environ.pop('LIBERAFX_FIXTURE_CACHE', None)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--prove', type=files.full_path, metavar='FOLDER')
    options = parser.parse_args()
    if options.prove:
        return prove(options.prove)
    failed = 0
    with concurrent.futures.ProcessPoolExecutor(PARTS) as pool:
        for scenario, problem in zip(SCENARIOS, pool.map(play, SCENARIOS)):
            name = scenario.__name__ if hasattr(scenario, '__name__') else f"{scenario.func.__name__} {scenario.keywords['part'] + 1}/{PARTS}"
            print(f'FAIL {name}: {problem}' if problem else f'PASS {name}')
            failed += bool(problem)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
