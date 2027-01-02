#!/usr/bin/env python3
"""Every text of ours that shows or writes a Unity shader for sprites has the property that LIBERA FX looks for.

A shader that takes its sprites from LiberaSprite.hlsl (`#pragma instancing_options procedural:LiberaSpriteSetup`) says so with the property
_LiberaReadsSpriteInstances, because Unity cannot tell. Without it its sprites are drawn plain: no colour, no flipbook, no material
parameters. So this line has to be in each file that names LiberaSpriteSetup, and in each guide and shader file that names LiberaSprite.hlsl:

    [HideInInspector] _LiberaReadsSpriteInstances("", Float) = 1

A .shader file needs it outside of comments. Release notes of older versions are left as they are.

Usage: python Tools/Test-SpriteShaders.py [repository root]"""
import re
import subprocess
import sys
from pathlib import Path

SETUP, INCLUDE, PROPERTY = 'LiberaSpriteSetup', 'LiberaSprite.hlsl', '_LiberaReadsSpriteInstances'
LINE = re.compile(r'^(?!\s*//).*\[HideInInspector\]\s*' + PROPERTY + r'\s*\(.*Float\)\s*=\s*1', re.M)
GUIDES = ('.md', '.txt', '.hlsl', '.cginc')
# The pass of LIBERA FX's own shader: LiberaSprite.shader, which includes it, has the property. And a list of files, and this file.
NOT_SEARCHED = ('Plugins/Unity/Runtime/Resources/LiberaSpritePass.hlsl', 'docs/design/feature-graph.md', 'Tools/Test-SpriteShaders.py')
RELEASES = re.compile(r'docs/site/(?:ja/)?releases/')


def fault(name: str, text: str) -> bool:
    if name in NOT_SEARCHED or RELEASES.match(name):
        return False
    if name.endswith('.shader'):
        return SETUP in text and not LINE.search(text)
    return (SETUP in text or INCLUDE in text and name.endswith(GUIDES)) and PROPERTY not in text


def self_test() -> None:
    line = f'[HideInInspector] {PROPERTY}("", Float) = 1'
    pragma = f'#pragma instancing_options procedural:{SETUP}'
    for name, text, wanted in (
            ('a.shader', pragma, True), ('a.shader', f'// {line}\n{pragma}', True), ('a.shader', f'Properties {{ {line} }}\n{pragma}', False),
            ('a.shader', 'Shader "Other" {}', False), ('a.cs', f'"{pragma}"', True), ('a.cs', f'"{line}{pragma}"', False),
            ('a.cs', f'// whose shader includes {INCLUDE}', False), ('a.md', f'include `{INCLUDE}`', True), ('a.md', f'include `{INCLUDE}`\n{line}', False),
            ('docs/site/ja/releases/1.md', SETUP, False)):
        assert fault(name, text) == wanted, (name, text, wanted)


def main() -> int:
    self_test()
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    listed = subprocess.run(['git', '-C', str(root), 'grep', '-l', '-I', '--untracked', '-e', SETUP, '-e', re.escape(INCLUDE)],
                            capture_output=True, text=True, encoding='utf-8')
    names = listed.stdout.split('\n')[:-1]
    faults = [name for name in names if fault(name, (root / name).read_text(encoding='utf-8-sig'))]
    for name in faults:
        print(f'FAIL: {name} has a sprite shader without the property {PROPERTY} (Tools/Test-SpriteShaders.py says why)')
    if not names:
        print('FAIL: no file with a sprite shader was found: ' + listed.stderr.strip())
    elif not faults:
        print(f'PASS: the property of sprite shaders is in every text that needs it ({len(names)} files name them)')
    return 1 if faults or not names else 0


if __name__ == '__main__':
    sys.exit(main())
