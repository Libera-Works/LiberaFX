#!/usr/bin/env python3
"""Every hand-written shader of the Unity package that draws into a camera's picture picks the eye (#220).

XR can draw both eyes in one pass. Then a vertex shader has to say for which eye its vertex is, and a pixel shader has to know it before it
reads a picture of the screen, with Unity's macros. So in each such file

- a struct with SV_POSITION has UNITY_VERTEX_OUTPUT_STEREO, and a vertex struct with SV_VertexID or POSITION has UNITY_VERTEX_INPUT_INSTANCE_ID;
- as many functions as set up an instance (UNITY_SETUP_INSTANCE_ID) say the eye (UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO);
- each function that gives an SV_Target begins with UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX.

NOT_YET lists the shaders that show one eye only. Generated ones (the Shader SDK's) have one matrix for the view.

Usage: python Tools/Test-StereoShaders.py [repository root]"""
import re
import sys
from pathlib import Path

RUNTIME = 'Plugins/Unity/Runtime'
GENERATED = 'AUTO-GENERATED'
NOT_YET = {
    'PostProcess/': 'the screen: URP\'s own vertex shader and LIBERA_POST_EYE, the built-in pipeline draws each eye by itself',
}
OUTPUT = re.compile(r'struct\s+\w+\s*\{[^}]*:\s*SV_POSITION\b[^}]*\}', re.S)
INPUT = re.compile(r'struct\s+\w+\s*\{[^}]*:\s*(?:SV_VertexID|POSITION)\b[^}]*\}', re.S)
TARGET = re.compile(r'(\w+)\s*\([^()]*\)\s*:\s*SV_Target\d?\s*\{\s*(\w*)')


def faults(text: str) -> list[str]:
    text = re.sub(r'//[^\n]*', '', text)
    wrong = ['a struct with SV_POSITION without UNITY_VERTEX_OUTPUT_STEREO' for item in OUTPUT.findall(text) if 'UNITY_VERTEX_OUTPUT_STEREO' not in item]
    wrong += ['a vertex struct without UNITY_VERTEX_INPUT_INSTANCE_ID' for item in INPUT.findall(text) if 'UNITY_VERTEX_INPUT_INSTANCE_ID' not in item]
    if text.count('UNITY_SETUP_INSTANCE_ID(') != text.count('UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO('):
        wrong.append('UNITY_SETUP_INSTANCE_ID and UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO do not come together')
    wrong += [f'{name} does not begin with UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX' for name, first in TARGET.findall(text)
              if first != 'UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX']
    return wrong


def self_test() -> None:
    good = ('struct A { float4 p : POSITION; UNITY_VERTEX_INPUT_INSTANCE_ID }; struct V { float4 p : SV_POSITION; UNITY_VERTEX_OUTPUT_STEREO };\n'
            'V vert(A a) { V o; UNITY_SETUP_INSTANCE_ID(a); UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o); return o; }\n'
            'half4 frag(V i) : SV_Target { UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i); return 1; }')
    assert not faults(good), faults(good)
    for part in ('UNITY_VERTEX_INPUT_INSTANCE_ID', 'UNITY_VERTEX_OUTPUT_STEREO', 'UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO(o);',
                 'UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX(i);'):
        assert len(faults(good.replace(part, ''))) == 1, (part, faults(good.replace(part, '')))


def main() -> int:
    self_test()
    root = (Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent) / RUNTIME
    found, wrong, generated = 0, [], []
    for path in sorted([*root.rglob('*.shader'), *root.rglob('*.hlsl')]):
        name, text = path.relative_to(root).as_posix(), path.read_text(encoding='utf-8-sig')
        if 'SV_POSITION' not in text and 'SV_Target' not in text or any(name.startswith(each) for each in NOT_YET):
            continue
        if GENERATED in text:
            generated.append(path.stem)
            continue
        found += 1
        wrong += [f'{name}: {each}' for each in faults(text)]
    for each in wrong:
        print(f'FAIL: {each}')
    if not found:
        print('FAIL: no shader was found')
    elif not wrong:
        print(f'PASS: {found} shader files pick the eye. Generated, one eye only: {", ".join(generated)}')
    return 1 if wrong or not found else 0


if __name__ == '__main__':
    sys.exit(main())
