"""Which C# files of Tests/ the compiler fixtures are written with, and which engine and native tests read them (#597). Nothing is listed here:
- regen-fixtures.py says which switch of Tests/Program.cs writes to which place;
- Tests/Program.cs says what a switch calls, and from there the calls are followed from member to member;
- smokes.json, verifications.json, the arguments of run-ue-tests.py, Core/tests/cmake, Tests/Engines and the code of a test say what
  it reads.
A place is the first part of a path among the fixtures: "pp" for all of pp/, "gpu-model.lfxp".
The local CI selects in a folder with few files and the list of git: what is not there is read from git."""
import ast
import collections
import dataclasses
import functools
import json
import re
import subprocess
from pathlib import Path

from . import native_tests
from .program_switches import PROGRAM, read_blocks

SCRIPTS = '.agents/skills/liberafx-local-test-suites/scripts'
WRITER_SCRIPT, UNREAL_SCRIPT = f'{SCRIPTS}/regen-fixtures.py', f'{SCRIPTS}/run-ue-tests.py'
GODOT, UNITY = 'Plugins/Godot/Tests/smokes.json', 'Plugins/Unity/Editor/Tests/verifications.json'
UNREAL_TEST = re.compile(r'IMPLEMENT_\w*TEST\w*\s*\([^"]*"([\w.]+)"')
TYPE = re.compile(r'(?:[a-z]+ )*?(?:class|record struct|record class|record|struct|enum|interface) (\w+)')
_MEMBER = re.compile(r' {4}[^\s{})/#\[]')
_CHAIN = re.compile(r'(\.\s*)?([A-Za-z_]\w*(?:\s*[?!]?\.\s*[A-Za-z_]\w*)*)')
_GIVEN = re.compile(r'\{fixtures\}(?:/([\w.-]+))?')          # in a manifest; without a place it is the whole folder
_WRITTEN = re.compile(r'''["']/?([\w.-]+)(?=["'/])''')          # the beginning of a path in the code of a test


def texts(repository: Path, *paths: str) -> dict[str, str]:
    """The tracked files of these pathspecs."""
    def git(*arguments: str, given: str = '') -> bytes:
        return subprocess.run(['git', '-C', str(repository), *arguments], input=given.encode(), stdout=subprocess.PIPE, check=True).stdout
    listed = [path for path in git('ls-files', '-z', '--', *paths).decode().split('\0') if path]
    found = {path: (repository / path).read_bytes() for path in listed if (repository / path).is_file()}
    if missing := [path for path in listed if path not in found]:
        out = git('cat-file', '--batch', given=''.join(f':{path}\n' for path in missing))
        for path in missing:
            head, _, out = out.partition(b'\n')
            size = int(head.split()[2])
            found[path], out = out[:size], out[size + 1:]
    return {path: found[path].decode('utf-8-sig', errors='replace').replace('\r\n', '\n') for path in listed}


def constant(text: str, name: str):
    """The literal that a script gives this name."""
    return next(ast.literal_eval(node.value) for node in ast.parse(text).body if isinstance(node, ast.Assign) and node.targets[0].id == name)


def places_of_switches(script: str) -> dict[str, set[str]]:
    found = collections.defaultdict(set)
    folders = {switch: folder for switch, (_, folder) in constant(script, 'FOLDER_VARIABLES').items()}
    for switch, *rest in constant(script, 'WRITERS'):
        found[switch].add(folders.get(switch) or rest[0].partition('/')[0])
    return found


@dataclasses.dataclass(eq=False)
class Member:
    owner: str      # the class at the start of a line
    file: str
    text: str


class Code:
    """The members of the classes in C# files, as the code is laid out: a class starts at the start of a line, its members at 4 spaces."""

    def __init__(self, files: dict[str, str]):
        self.members: dict[str, dict[str, list[Member]]] = collections.defaultdict(lambda: collections.defaultdict(list))
        self.extensions: dict[str, list[Member]] = collections.defaultdict(list)
        self.calls: dict[Member, list[Member]] = {}
        for file, text in files.items():
            owner, begun = '', []
            for line in [*text.split('\n'), 'class End']:
                kind = TYPE.match(line)
                if kind or owner and _MEMBER.match(line):
                    self._add(owner, file, begun)
                    owner, begun = kind[1] if kind else owner, []
                if owner:
                    begun.append(re.sub(r'(?<!:)//.*', '', line))

    def _add(self, owner: str, file: str, lines: list[str]) -> None:
        if not lines:
            return
        head, member = lines[0].strip(), Member(owner, file, '\n'.join(lines))
        kind = TYPE.match(head)
        name = kind or re.search(r'(\w+)\s*(?:<[^<>()]*>)?\s*\(', head) or re.search(r'(\w+)\s*(?:[=;{,]|$)', head)
        self.members[owner][name[1] if name else ''].append(member)
        if name and '(this ' in member.text.partition('{')[0]:
            self.extensions[name[1]].append(member)

    def used(self, text: str, owner: str) -> list[Member]:
        """What the text names: X.Member, a member of its own class, an extension, or all of a class that stands alone."""
        found = []
        for match in _CHAIN.finditer(text):
            chain = re.split(r'\s*[?!]?\.\s*', match[2])
            for index, name in enumerate(chain):
                if name in self.members and not (index and chain[index - 1] in self.members):
                    members, after = self.members[name], chain[index + 1] if index + 1 < len(chain) else None
                    found += [one for many in members.values() for one in many] if after is None else members.get(after, members.get(name, []))
                elif not index and not match[1] and owner in self.members:
                    found += self.members[owner].get(name, [])
                if index or match[1]:
                    found += self.extensions.get(name, [])
        return found

    def files(self, text: str) -> set[str]:
        """The files of all that a text outside the classes calls, and of what that calls."""
        seen, queue = set(), self.used(text, '')
        while queue:
            member = queue.pop()
            if member not in seen:
                seen.add(member)
                if member not in self.calls:
                    self.calls[member] = self.used(member.text, member.owner)
                queue += self.calls[member]
        return {member.file for member in seen}


class FixtureUse:
    """Read when it is asked for the first time: only a change below Tests/ needs it."""

    def __init__(self, repository: Path):
        self.repository = repository

    def places(self, path: str) -> set[str]:
        """The places that are written with a file."""
        return self.writers.get(path, set()) if re.fullmatch(r'Tests/.*\.cs', path) and path != PROGRAM else set()

    @functools.cached_property
    def switches(self) -> dict[str, set[str]]:
        return places_of_switches(texts(self.repository, WRITER_SCRIPT)[WRITER_SCRIPT])

    @functools.cached_property
    def writers(self) -> dict[str, set[str]]:
        """File -> the places that are written with it."""
        code, found = texts(self.repository, 'Tests/*.cs'), collections.defaultdict(set)
        lines = code.pop(PROGRAM).split('\n')   # its class would lead from each switch to all others
        calls = Code(code)
        for block in read_blocks(lines, set()) or []:
            if places := {place for switch in block.names & self.switches.keys() for place in self.switches[switch]}:
                for file in calls.files('\n'.join(lines[block.start - 1:block.end])):
                    found[file] |= places
        return dict(found)

    @functools.cached_property
    def readers(self) -> dict[str, dict[str, set[str]]]:
        """Kind -> test of an engine or of Core -> the places it reads."""
        every = {place for places in self.switches.values() for place in places}

        def written(*code: str) -> set[str]:
            return {place for text in code for place in _WRITTEN.findall(text)} & every
        shared = written(*texts(self.repository, 'Tests/Engines/*.py').values())   # what a player of the shared tests reads
        found: dict[str, dict[str, set[str]]] = {'godot': {}, 'unity': {}, 'unreal': collections.defaultdict(set)}
        unity = texts(self.repository, f'{UNITY.rpartition("/")[0]}/*.cs')
        for kind, file, key in (('godot', GODOT, 'smokes'), ('unity', UNITY, 'verifications')):
            for test, about in json.loads(texts(self.repository, file)[file])[key].items():
                given = set(_GIVEN.findall(json.dumps(about)))
                reads = {entry['from'].partition('/')[0] for entry in about.get('files', [])} | given
                if about.get('sharedTests'):
                    reads |= shared
                elif '' in given:
                    name = test.split('.')[-2] if kind == 'unity' else test
                    reads |= written(*(text for path, text in unity.items() if re.match(rf'{name}\b', path.rpartition('/')[2])))
                found[kind][test] = reads & every
        arguments = {name: place.partition('/')[0] for name, place in constant(texts(self.repository, UNREAL_SCRIPT)[UNREAL_SCRIPT], 'FIXTURES').items()}
        code = texts(self.repository, 'Plugins/Unreal/*.cpp', 'Plugins/Unreal/*.h')
        said = {path.rpartition('/')[2]: {arguments[word] for word in re.findall(r'\bLibera\w+', text) if word in arguments} for path, text in code.items()}
        for path, text in code.items():
            for test in UNREAL_TEST.findall(text):
                places = said[path.rpartition('/')[2]].union(*(said.get(header.rpartition('/')[2], set()) for header in re.findall(r'#include "([^"]+)"', text)))
                found['unreal'][test] |= shared if '.' in places else places & every
        sources = texts(self.repository, 'Core/tests/*.cpp')

        def opened(files: list[str]) -> set[str]:
            code = [sources[file] for file in files]
            return every if any('directory_iterator' in text for text in code) else written(*code)
        registered = '\n'.join(texts(self.repository, f'{native_tests.FOLDER}/*.cmake').values())   # a program may stand in another file
        found['ctest'] = {test: places & every | opened(files) for test, (places, files) in native_tests.fixture_readers(registered).items()}
        return {kind: dict(tests) for kind, tests in found.items()}

    def read_by(self, places: set[str]) -> dict[str, list[str]]:
        """Kind -> the tests that read one of the places."""
        return {kind: sorted(test for test, reads in tests.items() if reads & places) for kind, tests in self.readers.items()} if places else {}
