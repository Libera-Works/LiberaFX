"""What Core/tests/cmake/<feature>.cmake says of the native tests (#597): their names, and the files they are built from. A feature of
Tools/test-features.json has the tests and the test sources of its own file without a list. The CI runs Tools/Write-FeatureGraph.py
with this file and questions.py alone, so it imports nothing of liberatools."""
import fnmatch
import re
from pathlib import Path

FOLDER = 'Core/tests/cmake'
LOOP = re.compile(r'\bforeach\(\s*(\w+)(\s+IN\s+ITEMS)?\s([^)]*)\)((?:(?!\bforeach\().)*?)\bendforeach\([^)]*\)', re.DOTALL)
FUNCTION = re.compile(r'\bfunction\(\s*(\w+)([^)]*)\)(.*?)\bendfunction\([^)]*\)', re.DOTALL)
FILE_NAME = re.compile(r'get_filename_component\(\s*(\w+)\s+"?([^\s")]+)"?\s+NAME\s*\)')


def _with(text: str, values: dict[str, str]) -> str:
    for name, value in values.items():
        text = text.replace('${' + name + '}', value)
    return text


def written_out(text: str) -> str:
    """The commands without comments, and with those of a loop over written names and of a function once for each name or call.
    What cannot be read that way keeps its ${...}."""
    text = re.sub(r'^[ \t]*#.*$', '', text, flags=re.MULTILINE)
    for name, parameters, body in FUNCTION.findall(text):
        text = FUNCTION.sub(lambda found, name=name: '' if found[1] == name else found[0], text)

        def called(call: re.Match, parameters: str = parameters, body: str = body) -> str:
            return _with(body, dict(zip(parameters.split(), call[1].split())))
        text = re.sub(rf'\b{name}\(([^)]*)\)', called, text)

    def loop(found: re.Match) -> str:
        variable, body, items = found[1], found[4], found[3].split()
        if not found[2] and items[:1] == ['IN'] or any('$' in item for item in items):
            return found[0]
        rounds = []
        for item in items:
            once = _with(body, {variable: item.strip('"')})
            rounds.append(_with(once, {name: path.rsplit('/', 1)[-1] for name, path in FILE_NAME.findall(once)}))
        return '\n'.join(rounds)
    return LOOP.sub(loop, text)


def registered(text: str) -> list[str]:
    """The names of the tests that such a file adds."""
    return re.findall(r'\badd_test\(\s*NAME\s+([^\s)]+)', written_out(text))


def sources(text: str) -> list[str]:
    """The files of Core/tests that such a file names, as paths of the repository."""
    return [f'Core/{path}' for path in dict.fromkeys(re.findall(r'(?<![\w./-])tests/[\w./-]+\.\w+(?![\w./${-])', written_out(text)))]


def fixture_readers(text: str) -> dict[str, tuple[set[str], list[str]]]:
    """Test -> the first part of each path among the compiler fixtures that its registration gives it, and, when it gets the whole
    folder, the sources that say what they open there."""
    text = written_out(text)
    text = _with(text, dict(re.findall(r'\bset\(\s*(\w+)\s+"(\$\{LIBERAFX_RUNTIME_FIXTURE_ROOT\}[^"]*)"', text)))
    programs = {name: re.findall(r'tests/[\w./-]+\.cpp', files) for name, files in re.findall(r'\badd_executable\(\s*(\S+)\s([^)]*)\)', text)}
    found: dict[str, tuple[set[str], list[str]]] = {}
    for call, words in re.findall(r'\b(add_test|set_tests_properties)\(((?:[^()"]|"[^"]*"|\([^()]*\))*)\)', text):
        given = re.findall(r'\$\{LIBERAFX_RUNTIME_FIXTURE_ROOT\}(?:/([\w.-]+))?', words)
        names = words.partition('PROPERTIES')[0].split() if call == 'set_tests_properties' else words.split()[1:2]
        for name in names if given else ():
            places, files = found.setdefault(name, (set(), []))
            places.update(place for place in given if place)
            if '' in given:
                files += [f'Core/{path}' for word in words.split() for path in programs.get(word, ())]
    return found


def with_native_tests(data: dict, folder: Path) -> dict:
    """The graph with what the registration files say: each feature has its own file, the sources named there, and the tests. A
    source that runs every test (ownership.everything) stays outside every feature."""
    for feature in data['features']:
        file = folder / f"{feature['id']}.cmake"
        if not file.is_file():
            continue
        text = file.read_text(encoding='utf-8-sig')
        paths = [f'{FOLDER}/{file.name}', *(path for path in sources(text) if not any(fnmatch.fnmatch(path, glob) for glob in data['ownership']['everything']))]
        feature['paths'] = list(dict.fromkeys([*feature.get('paths', []), *paths]))
        tests = feature.setdefault('tests', {})
        if names := list(dict.fromkeys([*registered(text), *tests.get('ctest', [])])):
            tests['ctest'] = names
    return data
