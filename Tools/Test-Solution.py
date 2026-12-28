#!/usr/bin/env python3
"""LiberaFx.slnx opens and builds in an IDE: every project in it exists, and so does every project that one of them refers to, in it too.

The command line follows references by itself. An IDE restores the packages of the projects in the solution only: a project that is
referred to but not listed ends with NETSDK1004 (no project.assets.json).

Usage: python Tools/Test-Solution.py [repository root]"""
import os
import sys
import xml.etree.ElementTree as ElementTree
from pathlib import Path

SOLUTION = 'LiberaFx.slnx'


def faults(root):
    listed = [project.get('Path').replace('\\', '/') for project in ElementTree.parse(root / SOLUTION).iter('Project')]
    found = [f'{path} is listed twice' for path in sorted({path for path in listed if listed.count(path) > 1})]
    for path in dict.fromkeys(listed):
        project = root / path
        if not project.is_file():
            found.append(f'{path} does not exist')
            continue
        for reference in ElementTree.parse(project).iter('ProjectReference'):
            if not (include := reference.get('Include')):
                continue
            target = Path(os.path.relpath(project.parent / include.replace('\\', '/'), root)).as_posix()
            if target not in listed:
                found.append(f'{target} is not listed, but {path} refers to it')
    return found


def main():
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    found = faults(root)
    for fault in found:
        print(f'FAIL: {SOLUTION}: {fault}')
    if not found:
        print(f'PASS: {SOLUTION} lists every project that its projects refer to')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
