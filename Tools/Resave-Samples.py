#!/usr/bin/env python3
"""Writes the bundled samples in the form that the editor saves since #417, without starting the editor.

The indentation goes (a line stays for each property, node, wire and history entry), and so does the second copy of the graph in the
history. The text of every value stays as it is, and each file is compared with its old content before it is written. Running it
again changes nothing.

  python Tools/Resave-Samples.py        # every sample, those of the sample projects, and the Godot test project
"""
import json
import re
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|[^\s"]+|\s+')
DECODER = json.JSONDecoder()


def compact(text: str) -> str:
    return ''.join(token for token in TOKEN.findall(text) if not token.isspace())


def items(text: str) -> list[str]:
    """The items of a compact array, as they are written."""
    at, found = 1, []
    while text[at] != ']':
        at += text[at] == ','
        end = DECODER.raw_decode(text, at)[1]
        found.append(text[at:end])
        at = end
    return found


def members(text: str) -> list[tuple[str, str]]:
    """The names (with their quotes) and values of a compact object, as they are written."""
    at, found = 1, []
    while text[at] != '}':
        at += text[at] == ','
        colon = DECODER.raw_decode(text, at)[1]
        end = DECODER.raw_decode(text, colon + 1)[1]
        found.append((text[at:colon], text[colon + 1:end]))
        at = end
    return found


def lines(parts: list[str], ends: str) -> str:
    return ends[0] + ','.join('\n' + part for part in parts) + ('\n' if parts else '') + ends[1]


def entry(text: str) -> str:
    kept = [(name, value) for name, value in members(text)
            if name not in ('"State"', '"ArchiveId"') and value not in ('null', 'false') and (name, value) != ('"ArchiveIndex"', '0')]
    return '{' + ','.join(f'{name}:{value}' for name, value in kept) + '}'


def history(text: str, file: Path) -> str:
    parts = dict(members(text))
    entries = items(parts['"Entries"'])
    if len(entries) != 1:
        raise SystemExit(f'{file}: {len(entries)} undo steps. Only a file with one state can be written without the editor.')
    parts['"Entries"'] = lines([entry(entries[0])], '[]')
    parts['"Archives"'] = '[]'
    return lines([f'{name}:{value}' for name, value in parts.items()], '{}')


def resave(file: Path) -> tuple[int, int]:
    before = file.read_bytes()
    parts = []
    for name, value in members(compact(before.decode('utf-8-sig'))):
        if name == '"History"':
            if value == 'null':
                continue
            value = history(value, file)
        elif value[0] == '[':
            value = lines(items(value), '[]')
        parts.append(f'{name}:{value}')
    after = (lines(parts, '{}') + '\n').encode()
    old, new = json.loads(before.decode('utf-8-sig')), json.loads(after)
    old.pop('History', None), new.pop('History', None)
    if old != new:
        raise SystemExit(f'{file}: a value would change.')
    if after != before:
        file.write_bytes(after)
    return len(before), len(after)


def main() -> int:
    files = [*sorted((REPOSITORY / 'Editor/Assets/Samples').glob('*.lfxproj')), *sorted((REPOSITORY / 'Samples').glob('*/effects/*.lfxproj')),
             REPOSITORY / 'Plugins/Godot/Tests/clock.lfxproj']
    sizes = [resave(file) for file in files]
    print(f'{len(files)} files: {sum(size[0] for size in sizes) / 1e6:.1f} MB before, {sum(size[1] for size in sizes) / 1e6:.1f} MB now')
    return 0


if __name__ == '__main__':
    sys.exit(main())
