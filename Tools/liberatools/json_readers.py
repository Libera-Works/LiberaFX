"""#589: which files of a game read JSON (Tools/Test-JsonReaders.py explains the rule and the table)."""
import json
import re
from pathlib import Path

from . import test_selection

TABLE = 'Tools/json-readers.json'
UNREAL = 'Plugins/Unreal/LiberaRuntimeForUnreal/'
GAME = ('Core/Source/', 'Core/include/', UNREAL + 'Source/', 'Plugins/Unity/', 'Plugins/Godot/')
TESTS = {'tests', 'test', 'benchmarks'}
CPP, CSHARP, GDSCRIPT = ('.h', '.hpp', '.inl', '.cpp', '.cc', '.c', '.mm'), ('.cs',), ('.gd',)

# A string or a comment, whichever begins first: a // within a string begins no comment, and a quote within a comment no string.
_C_COMMENT = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*.*?\*/', re.S)
_GD_COMMENT = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|#[^\n]*', re.S)

# What turns text into values; each match counts. A short name for Core's reader counts too, because the calls behind it cannot be seen.
_READS = {
    CPP: re.compile(r'\bjson\s*::\s*parse\b|\busing\s+namespace\s+(?:\w+\s*::\s*)*json\b|\bnamespace\s+\w+\s*=\s*(?:\w+\s*::\s*)*json\b|'
                    r'\bFJsonSerializer\s*::\s*Deserialize\w*|\bTJsonReader\w*\s*<|\bFJsonStringReader\b|\bJson(?:Object|Array)StringTo\w+|'
                    r'\bFJsonSerializable\b|\bJSON\s*::\s*parse\w*|\bRef\s*<\s*(?:\w+\s*::\s*)?JSON\s*>'),
    CSHARP: re.compile(r'\bJsonUtility\s*\.\s*FromJson\w*|\bEditorJsonUtility\s*\.\s*FromJson\w*|\bJsonSerializer\s*\.\s*Deserialize\w*|'
                       r'\bJson(?:Document|Node|Element)\s*\.\s*Parse\w*|\bUtf8JsonReader\b|\bJsonConvert\s*\.\s*(?:Deserialize|Populate)\w*|'
                       r'\bJ(?:Object|Array|Token)\s*\.\s*(?:Parse|Load)\b|\bJsonTextReader\b|\bDataContractJsonSerializer\b'),
    GDSCRIPT: re.compile(r'\bJSON\s*\.\s*(?:parse\w*|new)\b'),
}
# What takes values out of JSON that another file has read.
_WALKS = {
    CPP: re.compile(r'\bLbJson\.h\b|\bjson\s*::\s*(?:Value|Kind|ParseError)\b|\bFJson(?:Object|Value)\w*'),
    CSHARP: re.compile(r'\bJson(?:Element|Document|Node)\b|\bJ(?:Object|Array|Token)\b'),
    GDSCRIPT: re.compile(r'(?!)'),
}


def language(path: str) -> tuple[str, ...] | None:
    suffix = Path(path).suffix.lower()
    return next((suffixes for suffixes in _READS if suffix in suffixes), None)


def count(path: str, text: str) -> int | None:
    """How often a file turns JSON into values; 0 when it only takes values that another file has read; None when it does neither."""
    if (kind := language(path)) is None:
        return None
    comment = _GD_COMMENT if kind is GDSCRIPT else _C_COMMENT
    text = comment.sub(lambda match: match[0] if match[0][0] in '"\'' else ' ', text)
    reads = len(_READS[kind].findall(text))
    return reads if reads or _WALKS[kind].search(text) else None


def editor_modules(plugin: str) -> set[str]:
    """The modules of the Unreal plugin that no game has."""
    return {module['Name'] for module in json.loads(plugin)['Modules'] if module['Type'].startswith(('Editor', 'UncookedOnly'))}


def in_game(path: str, editor: set[str]) -> bool:
    if not path.startswith(GAME) or TESTS & {part.lower() for part in path.split('/')[:-1]}:
        return False
    if path.startswith(UNREAL):
        return path[len(UNREAL + 'Source/'):].split('/')[0] not in editor
    return 'Editor' not in path.split('/') if path.startswith('Plugins/Unity/') else True


def found(repository: Path) -> dict[str, int]:
    """The files of a game that touch JSON, new ones that are not in Git yet included."""
    editor = editor_modules((repository / UNREAL / 'LiberaRuntimeForUnreal.uplugin').read_text(encoding='utf-8-sig'))
    listed = test_selection.git_paths(repository, 'ls-files', '--cached', '--others', '--exclude-standard')
    if listed is None:
        raise OSError(f'git does not list the files of {repository}')
    counts = {}
    for path in sorted(set(listed)):
        if in_game(path, editor) and language(path) and (repository / path).is_file():
            number = count(path, (repository / path).read_text(encoding='utf-8-sig', errors='replace'))
            if number is not None:
                counts[path] = number
    return counts


def known(table: dict) -> tuple[dict[str, int], list[str]]:
    """The files of the table with their counts, and what is wrong with the table itself."""
    counts, faults = {}, []
    for group in table['groups']:
        if not group.get('why'):
            faults.append(f'{TABLE}: a group without "why"')
        for path, number in group['files'].items():
            if path in counts:
                faults.append(f'{TABLE}: {path} is listed twice')
            counts[path] = number
    return counts, faults


def compare(now: dict[str, int], table: dict) -> list[str]:
    counts, faults = known(table)
    for path in sorted({*now, *counts}):
        here, listed = now.get(path), counts.get(path)
        if listed is None:
            faults.append(f'{path} reads JSON in a game. ' + (f'It turns text into values in {here} place(s).' if here else 'It takes values out of JSON that another file has read.'))
        elif here is None:
            faults.append(f'{path} reads no JSON any more (or is gone): take it out of {TABLE}')
        elif here > listed:
            faults.append(f'{path} turns JSON into values in {here} places, {listed} are known')
        elif here < listed:
            faults.append(f'{path} turns JSON into values in {here} place(s) only: write {here} instead of {listed} in {TABLE}')
    return faults
