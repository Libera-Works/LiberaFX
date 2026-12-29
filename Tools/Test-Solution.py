#!/usr/bin/env python3
"""LiberaFx.slnx opens and builds in an IDE: every project in it exists, and so does every project that one of them refers to, in it too.

The command line follows references by itself. An IDE restores the packages of the projects in the solution only: a project that is
referred to but not listed ends with NETSDK1004 (no project.assets.json).

The library that turns a graph into a package knows no user interface (#395): it and every project that it refers to use .NET alone, no
package and no other framework, and none of them is the editor.

Usage: python Tools/Test-Solution.py [repository root]"""
import os
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

SOLUTION = 'LiberaFx.slnx'
COMPILER = 'Converter/Compiler/LiberaFx.Compiler.csproj'


def references(root, path):
    """The projects that a project refers to, as paths from the root."""
    folder = (root / path).parent
    return [Path(os.path.relpath(folder / include.replace('\\', '/'), root)).as_posix()
            for reference in ElementTree.parse(root / path).iter('ProjectReference') if (include := reference.get('Include'))]


def compiler_faults(root):
    """What the library, or a project that it refers to, has beside .NET."""
    found, waiting, seen = [], [COMPILER], set()
    while waiting:
        if (path := waiting.pop()) in seen:
            continue
        seen.add(path)
        if path.startswith('Editor/'):
            found.append(f'{COMPILER} reaches the editor: {path}')
        elif not (root / path).is_file():
            found.append(f'{path} does not exist')
        else:
            project = ElementTree.parse(root / path)
            found += [f"{path} uses {item.get('Include')}: the library of {COMPILER} has .NET alone"
                      for kind in ('PackageReference', 'FrameworkReference') for item in project.iter(kind)]
            waiting += references(root, path)
    return found


def faults(root):
    listed = [project.get('Path').replace('\\', '/') for project in ElementTree.parse(root / SOLUTION).iter('Project')]
    found = [f'{path} is listed twice' for path in sorted({path for path in listed if listed.count(path) > 1})]
    for path in dict.fromkeys(listed):
        project = root / path
        if not project.is_file():
            found.append(f'{path} does not exist')
            continue
        for target in references(root, path):
            if target not in listed:
                found.append(f'{target} is not listed, but {path} refers to it')
    return found


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    found = [f'{SOLUTION}: {fault}' for fault in faults(root)] + compiler_faults(root)
    for fault in found:
        print(f'FAIL: {fault}')
    if not found:
        print(f'PASS: {SOLUTION} lists every project that its projects refer to, and {COMPILER} uses .NET alone')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
