#!/usr/bin/env python3
"""The runtime modules of a plugin do not need the engine's editor (#574, docs/design/foundation-2.md section 2.6).

Editor -> runtime, never back. What a finished game has is in modules of its own: they name no editor, development or test module and no
class of the engine's editor. What they need while a project is not cooked, they ask through an interface that the other side fills (Unreal:
ILiberaEditorServices, filled by the module LiberaUncooked).

A few places have to stay in a runtime class: data that the engine saves only for the editor, and functions that the engine calls on that class.
Tools/runtime-only.json lists each with its reason, by a text that the place holds (two places with the same text: a list of two reasons). A place that is not in the list fails, and so does an entry
whose place is gone. Each engine has its own entry there: the runtime folders, what they never name, and what opens a place for the editor.

Usage: python Tools/Test-RuntimeOnly.py [repository root]"""
import json
import re
import sys
from pathlib import Path

from liberatools.runtime_only import TABLE, check, places, runtime_files


def self_test(table: dict) -> None:
    """A place and a forbidden name are found, and what is none is not."""
    unreal = table['engines']['unreal']
    opens = re.compile(unreal['opens'])
    source = 'a\n#if WITH_EDITOR\nb\n#if X\nc\n#endif\nd\n#else\ne\n#endif\n#if !WITH_EDITOR\nf\n#endif\n#if X && WITH_EDITORONLY_DATA\ng\n#endif'
    found = places(source, opens)
    assert [number for number, _ in found] == [2, 14] and found[0][1].endswith('d\n#else'), found
    assert places('if (Engine::is_editor_hint()) a();\nb();', re.compile('is_editor_hint')) == [(1, 'if (Engine::is_editor_hint()) a();')]

    def faults(text: str, listed: dict[str, str | list[str]] | None = None) -> int:
        return len(check({'a.cpp': text}, {**unreal, 'places': {'a.cpp': listed} if listed else {}}, table['reasons']))

    reason = next(iter(table['reasons']))
    assert faults('#if WITH_EDITOR\nb\n#endif') == 1 and faults('#if WITH_EDITOR\nb\n#endif', {'b': reason}) == 0
    assert faults('#if WITH_EDITOR\nb\n#endif\n#if WITH_EDITOR\nb\n#endif', {'b': reason}) == 1, 'one entry is one place'
    assert faults('#if WITH_EDITOR\nb\n#endif\n#if WITH_EDITOR\nb\n#endif', {'b': [reason, reason]}) == 0
    assert faults('a', {'b': reason}) == 1 and faults('#if WITH_EDITOR\nb\n#endif', {'b': 'no such reason'}) == 1
    for text in ('PrivateDependencyModuleNames.Add("UnrealEd");', 'if (Target.bBuildEditor)', '"LiberaUncooked"', 'GEditor->A();', '#if WITH_DEV_AUTOMATION_TESTS',
                 '#include "LevelEditorViewport.h"', 'IMPLEMENT_SIMPLE_AUTOMATION_TEST(A, "a", b)'):
        assert faults(text) == 1, text
    for text in ('// GEditor and UnrealEd', '#include "EditorFramework/AssetImportData.h"', '#include "LiberaEditorServices.h"', 'if (GIsEditor) a();', '"LiberaGpuRuntime"'):
        assert faults(text) == 0, text


def main() -> int:
    repository = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent)
    table = json.loads((repository / TABLE).read_text(encoding='utf-8'))
    self_test(table)
    faults = []
    for name, engine in table['engines'].items():
        files = runtime_files(repository, engine)
        if not files:
            faults.append(f'{TABLE}: there are no runtime files of {name}')
        here = check(files, engine, table['reasons'])
        faults += here
        print(f'{name}: {len(files)} runtime files, {sum(map(len, engine["places"].values()))} listed places for the editor, {len(here)} fault(s)')
    for fault in faults:
        print('  ' + fault)
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())
