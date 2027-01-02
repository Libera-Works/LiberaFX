#!/usr/bin/env python3
"""No new place in the editor or the converter names a standard node (#648: a node is its definition; docs/design/nodes-out-of-the-body.md).

Every C# file of Editor/ and Converter/ is searched for names of nodes: as a text, as a constant, as an id and as an operator of the GPU.
Tools/node-names.json is the limit: how many places each file has today, and which names. More places in a file fail, and so does a name that
is not in the list. Fewer fail too, until the limit says so: it only gets lower. The compiler's own cards (groups, particles, Signals, plain
values) may stand in the code and are not counted; neither are tests, samples and generated files.

Ask the definition of a node what it is (a type, a place, a word in its JSON) and do not compare its name.

Usage: python Tools/Test-NodeNames.py [--root <repository>]
       --write            lowers the limit to the state of now; refused when there are more places
       --places <file>    writes every place: file, line, form, name, the line itself
       --summary          prints the sums that the design page gives"""
import argparse
import collections
import json
import sys
from pathlib import Path

from liberatools import node_names
from liberatools.cs_source import lex
from liberatools.node_names import compare, measure, state


def self_test() -> None:
    """Texts are found and comments are not; each change of the count has its answer."""
    _, texts = lex('var a = $"x{(b is "Add" ? "C" : d)}y"; // "No"\nvar r = """raw "Float" t"""; char q = \'"\'; var v = @"a""b"; /* "Z" */ f("End");')
    assert [text[1] for text in texts] == ['x{}y', 'Add', 'C', 'raw "Float" t', 'a""b', 'End'], texts
    limit = {'names': ['Add', 'Multiply'], 'files': {'a.cs': 2, 'b.cs': 1}}
    assert not compare(limit, limit)
    for now in ({'names': ['Add', 'Multiply'], 'files': {'a.cs': 3, 'b.cs': 1}}, {'names': ['Add', 'Multiply'], 'files': {'a.cs': 2, 'b.cs': 1, 'new.cs': 1}},
                {'names': ['Add', 'Multiply', 'Sin'], 'files': {'a.cs': 2, 'b.cs': 1}}, {'names': ['Add', 'Multiply'], 'files': {'a.cs': 1, 'b.cs': 1}},
                {'names': ['Add'], 'files': {'a.cs': 2, 'b.cs': 1}}):
        assert len(compare(now, limit)) == 1, now


def summary(groups, kinds, lines, apart) -> None:
    for name, places in groups.items():
        print(f'{name:10} {len(places):5} places in {len({place[0] for place in places}):3} files  ', dict(collections.Counter(place[2] for place in places)))
    nodes = [place for place in groups['product'] if place[2] != 'operator']
    print(f'{len(kinds)} nodes; without operators {len(nodes)} places in {len({place[0] for place in nodes})} files; apart: {dict(apart)}')


def main() -> int:
    sys.stdout.reconfigure(encoding='utf-8')
    arguments = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arguments.add_argument('--root', type=Path, default=Path(__file__).resolve().parent.parent)
    arguments.add_argument('--write', action='store_true')
    arguments.add_argument('--places', type=Path)
    arguments.add_argument('--summary', action='store_true')
    options = arguments.parse_args()
    self_test()
    found = measure(options.root)
    product = found[0]['product']
    if options.places:
        options.places.write_text(''.join('\t'.join(map(str, place)) + '\n' for place in product), encoding='utf-8', newline='\n')
    if options.summary:
        summary(*found)
    now, file = state(options.root, product), options.root / node_names.LIMIT
    limit = json.loads(file.read_text(encoding='utf-8')) if file.is_file() else None
    total = sum(now['files'].values())
    if options.write:
        if limit and (total > sum(limit['files'].values()) or set(now['names']) - set(limit['names'])):
            print('FAIL: there are more places or new names. The limit only gets lower.')
            return 1
        file.write_text(json.dumps(now, indent=1, ensure_ascii=False) + '\n', encoding='utf-8', newline='\n')
        limit = now
    faults = compare(now, limit) if limit else [f'{node_names.LIMIT} is missing']
    for fault in faults:
        print(f'FAIL: {fault}')
    if faults:
        print('A node is its definition (#648, docs/design/nodes-out-of-the-body.md). Ask the definition what the node is, and do not compare its name.')
    else:
        print(f"PASS: {total} places in {len(now['files'])} files name a standard node, as the limit says, and there is no new name")
    return bool(faults)


if __name__ == '__main__':
    sys.exit(main())
