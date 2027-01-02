#!/usr/bin/env python3
"""The shipped assets of the Unreal plugin that its own C++ makes are there, and none is older than what makes it (#525).

The editor makes a missing asset of Content/Materials and Content/PostProcess, and keeps one that it finds. So after a change of its maker
(LiberaUncooked/Private/Materials) the old file stays, and nobody sees it before a picture is wrong: the material of Distortion called a
shader function with its old arguments, and the whole screen was the engine's default material.

Tools/unreal-shipped-assets.json holds two hashes of each asset: the file, and the C++ that makes it, without comments and white space.
Red: an asset that the plugin names is missing, one that nothing makes is there, its maker has changed, or its file has and was not recorded.

Make an asset again with the OLDEST supported Unreal (liberafx-local-test-suites, Unreal), look at it, then record it with --write.

Usage: python Tools/Test-UnrealShippedAssets.py [--root <repository>]
       --write <name> ...   records assets that were made again (* works in a name)
       --same <name> ...    records a changed maker of assets that stay as they are: only when the change makes the same asset"""
import argparse
import fnmatch
import hashlib
import json
import re
import sys
from pathlib import Path

PLUGIN = Path('Plugins/Unreal/LiberaRuntimeForUnreal')
MAKERS = PLUGIN / 'Source/LiberaUncooked/Private/Materials'
NAMES = PLUGIN / 'Source/LiberaRuntimeForUnreal/Private/Procedural/LiberaProceduralMaterial.cpp'
RECORD = Path('Tools/unreal-shipped-assets.json')
COMMENT = re.compile(r'("(?:\\.|[^"\\])*")|//[^\n]*|/\*.*?\*/', re.S)
ROW = re.compile(r'^\s*\{Module::\w+, TEXT\("(\w+)"\).*$', re.M)


def plain(code: str) -> str:
    """Code without comments and includes."""
    return re.sub(r'^\s*#include.*$', '', COMMENT.sub(lambda match: match[1] or '', code.replace('\r\n', '\n')), flags=re.M)


def function(code: str, name: str) -> str:
    """The function or struct of that name: from its first line to the brace at the line's start."""
    found = re.search(r'^(?:struct |[\w:<>*& ]+[ *&])' + name + r'(?:\([^;{]*\))?\n\{.*?^\};?$', code, re.M | re.S)
    if not found:
        raise ValueError(f'{name} is not in the makers of the assets any more: change this check with them')
    return found[0]


def texts(code: str, table: str) -> list[str]:
    found = re.search(table + r'\[\] = \{(.*?)\};', code)
    if not found:
        raise ValueError(f'The table {table} is not in {NAMES} any more: change this check with it')
    return re.findall(r'TEXT\("(\w+)"\)', found[1])


def makers(names: str, procedural: str, sprite: str, post: str, graph: str) -> dict[str, str]:
    """Each asset (folder/name) that the plugin names, with the code that makes it."""
    names, procedural, sprite, post, graph = map(plain, (names, procedural, sprite, post, graph))
    helper, water = function(graph, 'FGraph'), function(sprite, 'WaterFade')
    made = {}
    for kind in texts(names, 'kinds'):
        for blend in texts(names, 'blends'):
            for side in ('Double', 'Single'):
                for fog in ('', '_NoFog') if blend in ('Alpha', 'Additive') else ('',):
                    made[f'Materials/M_Procedural_{kind}_{blend}_{side}{fog}'] = procedural + water + helper
    for name, maker in re.findall(r'name == TEXT\("(\w+)"\)\) return (\w+)\(', sprite):
        made['Materials/' + name] = function(sprite, maker) + helper
    made['Materials/RT_LiberaWaterExtent'] = water
    for module in (rows := ROW.findall(post)):
        own = ROW.sub(lambda row: row[0] if row[1] == module else '', post)
        made |= {f'PostProcess/M_Libera{module}': own, f'PostProcess/MI_Libera{module}': function(post, 'makeInstance')}
    if not rows or len(made) < 60:
        raise ValueError(f'Only {len(made)} assets were found in the makers: change this check with them')
    return made


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()[:16]


def recipe(code: str) -> str:
    return digest(re.sub(r'\s+', '', code).encode())


def faults(made: dict[str, str], files: dict[str, str], record: dict[str, dict]) -> list[str]:
    said = [f'{name} is not in the repository, but the plugin names it: make it' for name in made if name not in files]
    said += [f'{name} is in the repository, but nothing makes it: delete it' for name in files if name not in made]
    for name in made.keys() & files.keys():
        kept = record.get(name, {})
        if kept.get('file') != files[name]:
            said.append(f'{name} is another file than the recorded one: look at it, then --write')
        elif kept.get('maker') != made[name]:
            said.append(f'{name} is older than the C++ that makes it: make it again, then --write')
    return sorted(said + [f'{name} is recorded, but the plugin does not name it: --write anything' for name in record if name not in made])


def self_test() -> None:
    assert plain('#include "a.h"\nint a; // x\n/* y */auto b = TEXT("// kept");').split() == ['int', 'a;', 'auto', 'b', '=', 'TEXT("//', 'kept");']
    code = 'struct FGraph\n{\n    int a;\n};\nstatic UMaterial* makeDecal(const FString& name)\n{\n    if (a)\n    {\n    }\n}\nint b;\n'
    assert function(code, 'FGraph').endswith('};') and function(code, 'makeDecal').endswith('    }\n}')
    good = {'a': {'file': '1', 'maker': '2'}}
    assert not faults({'a': '2'}, {'a': '1'}, good) and recipe('a  b\n') == recipe('a b')
    for made, files, record, word in (({'a': '2'}, {}, good, 'not in the repository'), ({}, {'a': '1'}, {}, 'nothing makes it'), ({'a': '3'}, {'a': '1'}, good, 'older'),
                                      ({'a': '2'}, {'a': '9'}, good, 'another file'), ({}, {}, good, 'does not name it')):
        assert word in ' '.join(faults(made, files, record)), word


def main() -> int:
    self_test()
    arguments = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arguments.add_argument('--root', type=Path, default=Path(__file__).resolve().parent.parent)
    arguments.add_argument('--write', nargs='+', default=[])
    arguments.add_argument('--same', nargs='+', default=[])
    options = arguments.parse_args()
    read = lambda path: (options.root / path).read_text(encoding='utf-8-sig')  # noqa: E731
    made = {name: recipe(code) for name, code in makers(read(NAMES), *(read(MAKERS / f'Libera{part}') for part in (
        'ProceduralAssets.cpp', 'SpriteAssets.cpp', 'PostProcessAssets.cpp', 'MaterialGraph.h'))).items()}
    content = options.root / PLUGIN / 'Content'
    files = {path.relative_to(content).with_suffix('').as_posix(): digest(path.read_bytes()) for folder in ('Materials', 'PostProcess') for path in (content / folder).glob('*.uasset')}
    record = json.loads(read(RECORD)) if (options.root / RECORD).is_file() else {}
    for names, same in ((options.write, False), (options.same, True)):
        for pattern in names:
            chosen = [name for name in made.keys() & files.keys() if fnmatch.fnmatch(name.split('/')[1], pattern)]
            if not chosen:
                print(f'FAIL: no shipped asset has the name {pattern}')
                return 1
            for name in chosen:
                kept = record.get(name)
                if kept and not same and kept['file'] == files[name] and kept['maker'] != made[name]:
                    print(f'FAIL: {name} was not made again, its file is the old one. When the changed C++ makes the same asset, say so with --same.')
                    return 1
                if same and (not kept or kept['file'] != files[name]):
                    print(f'FAIL: {name} is not the recorded file: --same is for an asset that stays as it is')
                    return 1
                record[name] = {'file': files[name], 'maker': made[name]}
    if options.write or options.same:
        kept = {name: record[name] for name in sorted(record) if name in made}
        (options.root / RECORD).write_text(json.dumps(kept, indent=1) + '\n', encoding='utf-8', newline='\n')
        record = kept
    found = faults(made, files, record)
    for fault in found:
        print('FAIL: ' + fault)
    print('Tools/Test-UnrealShippedAssets.py says how.' if found else f'PASS: {len(files)} shipped assets of Unreal are there, and none is older than what makes it')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
