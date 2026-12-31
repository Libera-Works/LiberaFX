"""#574: which places of a runtime module belong to the engine's editor (Tools/Test-RuntimeOnly.py explains the rule and the table)."""
import re
from pathlib import Path

from . import json_readers, test_selection

TABLE = 'Tools/runtime-only.json'
_IF = re.compile(r'\s*#\s*if')
_ELSE = re.compile(r'\s*#\s*(?:else|elif)')
_END = re.compile(r'\s*#\s*endif')


def without_comments(text: str) -> str:
    """The same lines; a comment names an editor class without using it."""
    return json_readers._C_COMMENT.sub(lambda match: match[0] if match[0][0] in '"\'' else re.sub(r'[^\n]+', ' ', match[0]), text)


def places(text: str, opens: re.Pattern) -> list[tuple[int, str]]:
    """The editor-only places of a file, each with its first line's number: an #if with what it encloses (up to its #else), else the line alone.
    A place inside another one is part of that one."""
    lines, found, at = text.split('\n'), [], 0
    while at < len(lines):
        if not opens.search(lines[at]):
            at += 1
            continue
        first, depth = at, 0
        if _IF.match(lines[at]) or _ELSE.match(lines[at]):
            while at + 1 < len(lines):
                at += 1
                if _IF.match(lines[at]):
                    depth += 1
                elif depth and _END.match(lines[at]):
                    depth -= 1
                elif not depth and (_END.match(lines[at]) or _ELSE.match(lines[at])):
                    break
        found.append((first + 1, '\n'.join(lines[first:at + 1])))
        # An #elif that ends a place may begin the next one.
        at += 0 if at > first and _ELSE.match(lines[at]) and opens.search(lines[at]) else 1
    return found


def check(files: dict[str, str], engine: dict, reasons: dict[str, str]) -> list[str]:
    """What is wrong in the files of one engine's runtime modules (path: text)."""
    faults = []
    opens = re.compile(engine['opens'])
    never = [(re.compile(rule['pattern']), rule['why']) for rule in engine['never']]
    listed = engine['places']
    for path, text in sorted(files.items()):
        text = text if path.endswith('.gd') else without_comments(text)
        for number, line in enumerate(text.split('\n'), 1):
            faults += [f'{path}:{number}: "{match[0].strip()}": {why}' for pattern, why in never if (match := pattern.search(line))]
        known = {name: [why] if isinstance(why, str) else list(why) for name, why in listed.get(path, {}).items()}  # a list: one for each place
        given = [reason for why in known.values() for reason in why]
        faults += [f'{TABLE}: "{path}" names the reason "{reason}", which is not there' for reason in given if reason not in reasons]
        for number, place in places(text, opens):
            holds = next((name for name in known if name in place), None)
            if holds is None:
                faults.append(f'{path}:{number}: a place for the editor that is not in {TABLE}: {place.split(chr(10))[0].strip()}')
            else:
                known[holds].pop()
                if not known[holds]:
                    del known[holds]
        faults += [f'{path}: no place holds "{name}" any more: take it out of {TABLE}' for name in known]
    faults += [f'{path} is gone: take it out of {TABLE}' for path in listed if path not in files]
    return faults


def runtime_files(repository: Path, engine: dict) -> dict[str, str]:
    """The files of the runtime modules, new ones that are not in Git yet included."""
    listed = test_selection.git_paths(repository, 'ls-files', '--cached', '--others', '--exclude-standard')
    if listed is None:
        raise OSError(f'git does not list the files of {repository}')
    folders, suffixes = tuple(folder.rstrip('/') + '/' for folder in engine['runtime']), tuple(engine['files'])
    skipped = tuple(engine.get('not', ()))
    return {path: (repository / path).read_text(encoding='utf-8-sig', errors='replace') for path in sorted(set(listed))
            if path.startswith(folders) and path.endswith(suffixes) and not path.startswith(skipped or ('\0',)) and (repository / path).is_file()}
