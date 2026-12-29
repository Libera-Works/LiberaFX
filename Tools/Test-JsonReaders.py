#!/usr/bin/env python3
"""No new place in a game reads JSON (#589: a game parses no JSON while it runs; only the talk with the editor may).

Every file of Core and of the engine plugins that is in a finished game is searched for the JSON readers of its language: Core's LbJson.h,
Unreal's FJsonSerializer, Unity's JsonUtility and .NET's, Godot's JSON. Tools/json-readers.json lists today's readers with their count.
A file that is not in the list, or one that reads more often than the list says, fails. One that reads less often fails too, until the list
says so: the list only gets shorter. The code of tests and the editor modules of the plugins are not searched.

A reader made by hand (a search for "\\"name\\":" in a text) is not found.

Usage: python Tools/Test-JsonReaders.py [repository root]"""
import json
import sys
from pathlib import Path

from liberatools import json_readers
from liberatools.json_readers import compare, count, in_game

UNREAL = json_readers.UNREAL + 'Source/'


def self_test() -> None:
    """Each reader is found, and what is none is not."""
    for path, text, wanted in (
            ('a.cpp', 'auto ok = json::parse(text, root) && liberafx::json :: parse(b, c);', 2),
            ('a.cpp', 'namespace lj = liberafx::json;', 1),
            ('a.cpp', 'using namespace liberafx::json;', 1),
            ('a.cpp', '#include "liberafx/engine/Package/LbJson.h"', 0),
            ('a.h', 'auto read(const json::Value& root) -> bool;', 0),
            ('a.cpp', 'FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), root);', 2),
            ('a.cpp', 'FJsonObjectConverter::JsonObjectStringToUStruct(text, &out);', 1),
            ('a.cpp', 'auto value = godot::JSON::parse_string(text);', 1),
            ('a.cpp', 'FJsonSerializer::Serialize(value, TJsonWriterFactory<>::Create(&text));', None),
            ('a.cpp', '// json::parse(text)\n/* json::Value\n */ auto a = 1;', None),
            ('a.cpp', 'auto url = "http://a"; json::parse(url, b);', 1),
            ('a.cs', 'var a = JsonUtility.FromJson<A>(text); JsonUtility.FromJsonOverwrite(text, a);', 2),
            ('a.cs', 'using var a = JsonDocument.Parse(text);', 1),
            ('a.cs', 'JsonElement Read(JsonElement a) => a;', 0),
            ('a.cs', 'var text = JsonUtility.ToJson(a);', None),
            ('a.gd', 'var a = JSON.parse_string(text) # JSON.parse_string', 1),
            ('a.gd', 'var a := JSON.new()', 1),
            ('a.gd', 'print(JSON.stringify(a))', None),
            ('a.txt', 'json::parse', None)):
        assert count(path, text) == wanted, (path, text, count(path, text), wanted)
    editor = json_readers.editor_modules('{"Modules": [{"Name": "Play", "Type": "Runtime"}, {"Name": "Edit", "Type": "Editor"}]}')
    for path, wanted in (
            ('Core/Source/Gpu/A.cpp', True), ('Core/include/liberafx/A.h', True), ('Core/tests/A.cpp', False), ('Converter/Cpu/A.cs', False),
            (UNREAL + 'Play/Private/A.cpp', True), (UNREAL + 'Edit/Private/A.cpp', False), (UNREAL + 'Play/Private/Tests/A.cpp', False),
            ('Plugins/Unity/Runtime/A.cs', True), ('Plugins/Unity/Editor/A.cs', False), ('Plugins/Godot/src/A.cpp', True), ('Plugins/Godot/Tests/a.gd', False)):
        assert in_game(path, editor) == wanted, path
    table = {'groups': [{'why': 'x', 'files': {'a': 1, 'b': 0}}]}
    assert not compare({'a': 1, 'b': 0}, table)
    for now in ({'a': 1, 'b': 0, 'new': 0}, {'a': 1, 'b': 0, 'new': 2}, {'a': 2, 'b': 0}, {'a': 1, 'b': 1}, {'a': 0, 'b': 0}, {'a': 1}):
        assert len(compare(now, table)) == 1, now
    assert compare({'a': 1}, {'groups': [{'why': 'x', 'files': {'a': 1}}, {'why': 'y', 'files': {'a': 1}}]}), 'a file listed twice'


def main() -> int:
    self_test()
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    table = json.loads((root / json_readers.TABLE).read_text(encoding='utf-8'))
    now = json_readers.found(root)
    faults = compare(now, table)
    for fault in faults:
        print(f'FAIL: {fault}')
    if faults:
        print('A game parses no JSON while it runs (#589). Let the converter or the importer of the engine read it, and give the game a binary block '
              '(docs/design/slot-list-binary.md is an example). The talk with the editor is the exception.')
    else:
        print(f'PASS: {len(now)} known files read JSON in a game ({sum(now.values())} places turn text into values), and no other')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())
