"""Converts saved projects of an older preview: #114, #192 the stage list of every Procedural Texture, Material and
Model becomes its graph, #342 the Alpha / Additive choice of the renderer cards moves to the material,
#225 the custom slot numbers of GPU renderers become attribute names, #357 the old image noises become Noise.

    python Tools/Convert-ProceduralGraphs.py [--dry-run] [--drop-history] <file or folder> ...

A folder is searched for .lfxproj, .lfxgroup and .lfxmodule files (not through links).

Graphs: the "proceduralState" and "stage_..." parameters become a child graph and a few plain parameters, and the
wires to their stage pins get the new pin names. Only exposed values are pins now: the script exposes those with a wire.
Nodes that were never edited stay as they are.

Blending: only a material decides it now. The Procedural Material of a card that said Additive becomes additive; when
something else uses the same material, the card gets a copy of its own. A card that said Additive without a material
gets a plain white additive Procedural Material, with the card's soft particle and camera fades. A card that said Alpha,
and a card with an Engine Material, only lose the setting.

Custom slots: in a GPU renderer, the slot 0, 1 or 2 of Render Particle Custom and of a material link becomes the
attribute Custom0, Custom1 or Custom2. CPU renderers keep their numbers.

Noises: Value Noise, Gradient Noise, Cellular, Cell Edges, Fractal, Ridged and Curl become Noise and Curl Noise. Their pictures
change: a noise now always tiles, so its frequency becomes a whole Scale, and it moves by whole turns at about the old speed. Grain and
contrast stay about the same: a Color Ramp behind a Fractal gets other positions, and other nodes read the Fractal through a new grey ramp.

The saved edit history is converted with the document. The script needs no other file. Every other byte, the line
endings and a byte order mark stay. All files are checked before one is written: a file this script cannot convert stops the run. Running
it again changes nothing. Very old steps of a long edit history are saved compressed and cannot be converted: such a
file needs --drop-history, which keeps the document and forgets its undo steps. Keep a copy of the projects, as with any conversion.
"""
import argparse
import hashlib
import json
import os
import pathlib
import re
import sys
import uuid

EXTENSIONS = {".lfxproj", ".lfxgroup", ".lfxmodule"}
BOM = b"\xef\xbb\xbf"
MODEL = {"ProceduralModel", "89e9b18d-9ea2-48c0-bb26-a89000000001"}
TEXTURE = {"ProceduralTexture", "89e9b18d-9ea2-48c0-bb26-a89000000002"}
MATERIAL = {"ProceduralMaterial", "89e9b18d-9ea2-48c0-bb26-a89000000003"}
SPRITE_CARD = {"CpuParticleSpriteDraw", "7c7e1000-2521-4bdb-b8a0-210000000004"}
GPU_SPRITE_CARD = {"GpuParticleSpriteRenderer", "4bd4dd75-24f0-42cd-8159-e09c364dd6b6"}
RIBBON_CARD = {"GpuParticleRibbonRenderer", "864fea49-8719-4c36-a7d1-1f3000000005"}
ENGINE_MATERIAL = "7c7e1000-2521-4bdb-b8a0-210000000065"
GUID = re.compile(r"[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}$")
GPU_PARTICLE = {"GpuParticle", "57980d8e-701f-443c-91f6-8db56a09d2fc"}
GPU_RENDERERS = {"GpuParticleSpriteRenderer", "4bd4dd75-24f0-42cd-8159-e09c364dd6b6",
                 "GpuParticleModelRenderer", "df6caa6d-55d6-4663-8593-16afca2e41d1",
                 "GpuParticleMetaballRenderer", "b4c9e2a1-7d34-4f8e-9a12-5501a8b30001",
                 "GpuParticleDecalRenderer", "b4c9e2a1-7d34-4f8e-9a12-5501a8b30171",
                 "GpuParticleRibbonRenderer", "864fea49-8719-4c36-a7d1-1f3000000005"}
PARTICLE_CUSTOM = {"RenderParticleCustom", "4e7d6a10-5c1f-4b7e-9a10-000000000003"}
SHARED = "89e9b18d-9ea2-48c0-bb26-a890000000"
RESULT = SHARED + "ff"
COMPOSE3, COMPOSE4 = 41, 42
WIRE = re.compile(r"stage_([0-9a-fA-F]{32})_p(\d+)$")
# The image nodes by the number of the stage they replace, and the geometry nodes by the number of the modifier (-1 the
# shape): kind, name, input pins, (parameter, type, name).
# Written by python Tools/Test-ConvertProceduralGraphs.py --write-table, which also checks that it is current.
# <table>
NODES = {
    0: ('ImageUV', 'Image UV', (), ()),
    1: ('ImageConstant', 'Image Constant', (), (('red', 'float', 'Red'), ('green', 'float', 'Green'), ('blue', 'float', 'Blue'), ('alpha', 'float', 'Alpha'))),
    2: ('ImageTime', 'Image Time', (), ()),
    3: ('ImageTransformUV', 'Image Transform UV', ('uv',), (('scaleU', 'float', 'Scale U'), ('scaleV', 'float', 'Scale V'), ('offsetU', 'float', 'Offset U'), ('offsetV', 'float', 'Offset V'), ('angle', 'float', 'Angle'), ('centerU', 'float', 'Center U'), ('centerV', 'float', 'Center V'))),
    4: ('ImageLinear', 'Image Linear', ('uv',), (('directionU', 'float', 'Direction U'), ('directionV', 'float', 'Direction V'), ('offset', 'float', 'Offset'))),
    5: ('ImageRadial', 'Image Radial', ('uv',), (('centerU', 'float', 'Center U'), ('centerV', 'float', 'Center V'), ('scale', 'float', 'Scale'))),
    6: ('ImageRing', 'Image Ring', ('uv',), (('centerU', 'float', 'Center U'), ('centerV', 'float', 'Center V'), ('radius', 'float', 'Radius'), ('width', 'float', 'Width'), ('softness', 'float', 'Softness'))),
    7: ('ImageStripes', 'Image Stripes', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('phase', 'float', 'Phase'))),
    8: ('ImageChecker', 'Image Checker', ('uv',), (('repeatU', 'float', 'Repeat U'), ('repeatV', 'float', 'Repeat V'))),
    9: ('ImageValueNoise', 'Image Value Noise', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('seed', 'int', 'Seed'))),
    10: ('ImageGradientNoise', 'Image Gradient Noise', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('seed', 'int', 'Seed'))),
    11: ('ImageCellular', 'Image Cellular', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('seed', 'int', 'Seed'))),
    12: ('ImageCellEdges', 'Image Cell Edges', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('seed', 'int', 'Seed'))),
    13: ('ImageFractal', 'Image Fractal', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('octaves', 'int', 'Octaves'), ('roughness', 'float', 'Roughness'), ('seed', 'int', 'Seed'))),
    14: ('ImageRidged', 'Image Ridged', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('octaves', 'int', 'Octaves'), ('roughness', 'float', 'Roughness'), ('seed', 'int', 'Seed'))),
    15: ('ImageCurl', 'Image Curl', ('uv',), (('frequencyU', 'float', 'Frequency U'), ('frequencyV', 'float', 'Frequency V'), ('speedU', 'float', 'Speed U'), ('speedV', 'float', 'Speed V'), ('seed', 'int', 'Seed'))),
    16: ('ImageWarpUV', 'Image Warp UV', ('uv', 'offset'), (('amplitude', 'float', 'Amplitude'), ('center', 'float', 'Center'))),
    17: ('ImageAdd', 'Image Add', ('a', 'b'), ()),
    18: ('ImageMultiply', 'Image Multiply', ('a', 'b'), ()),
    19: ('ImageSubtract', 'Image Subtract', ('a', 'b'), ()),
    20: ('ImageMin', 'Image Min', ('a', 'b'), ()),
    21: ('ImageMax', 'Image Max', ('a', 'b'), ()),
    22: ('ImageLerp', 'Image Lerp', ('a', 'b'), (('blend', 'float', 'Blend'),)),
    23: ('ImagePower', 'Image Power', ('a',), (('power', 'float', 'Power'),)),
    24: ('ImageSaturate', 'Image Saturate', ('a',), ()),
    25: ('ImageInvert', 'Image Invert', ('a',), ()),
    26: ('ImageSmoothstep', 'Image Smoothstep', ('a',), (('lower', 'float', 'Lower'), ('upper', 'float', 'Upper'))),
    27: ('ImageColorRamp', 'Image Color Ramp', ('a',), (('startRed', 'float', 'Start Red'), ('startGreen', 'float', 'Start Green'), ('startBlue', 'float', 'Start Blue'), ('startAlpha', 'float', 'Start Alpha'), ('endRed', 'float', 'End Red'), ('endGreen', 'float', 'End Green'), ('endBlue', 'float', 'End Blue'), ('endAlpha', 'float', 'End Alpha'), ('lower', 'float', 'Lower'), ('upper', 'float', 'Upper'))),
    28: ('ImageChannel', 'Image Channel', ('a',), (('channel', 'int', 'Channel'),)),
    29: ('ImageAlphaMask', 'Image Alpha Mask', ('color', 'mask'), ()),
    30: ('ImageTextureSample', 'Image Texture Sample', ('uv',), (('textureSlot', 'int', 'Texture Slot'),)),
    31: ('ImageOutput', 'Image Output', ('a',), ()),
    32: ('ImageNormalMap', 'Image Normal Map', ('height',), (('strength', 'float', 'Strength'), ('step', 'float', 'Step'), ('flipY', 'float', 'Flip Y'))),
    33: ('ImageParticleNormalizedAge', 'Image Particle Normalized Age', (), ()),
    34: ('ImageParticleAge', 'Image Particle Age', (), ()),
    35: ('ImageParticleLife', 'Image Particle Life', (), ()),
    36: ('ImageParticleSeed', 'Image Particle Seed', (), ()),
    37: ('ImageParticleColor', 'Image Particle Color', (), ()),
    38: ('ImageParticleParam', 'Image Particle Param', (), (('parameterName', 'string', 'Parameter name'), ('parameterWidth', 'int', 'Value type'), ('link', 'string', 'Link id (renderer links name the parameter by it)'), ('source', 'vector4', 'Source (set by the compiler)'), ('lanes', 'vector4', 'Lanes (set by the compiler)'), ('laneComponents', 'vector4', 'Lane components (set by the compiler)'))),
    39: ('ImageFlipbookUV', 'Image Flipbook UV', ('uv', 'phase'), (('columns', 'int', 'Columns'), ('rows', 'int', 'Rows'), ('loop', 'int', 'Loop'), ('startFrame', 'int', 'Start Frame'))),
    40: ('ImageComposeVector2', 'Image Compose Vector2', ('x', 'y'), ()),
    41: ('ImageComposeVector3', 'Image Compose Vector3', ('x', 'y', 'z'), ()),
    42: ('ImageComposeVector4', 'Image Compose Vector4', ('x', 'y', 'z', 'w'), ()),
    43: ('ImageSpriteFlipbook', 'Image Sprite Flipbook', ('uv',), (('textureSlot', 'int', 'Texture Slot'),)),
    44: ('ImageSpriteFlipbookUV', 'Image Sprite Flipbook UV', ('uv',), (('spriteCell', 'int', 'Sprite Cell'),)),
    45: ('ImageSpriteTime', 'Image Sprite Time', (), (('spriteValue', 'int', 'Sprite Value'),)),
    47: ('ImageDistortionRing', 'Image Distortion Ring', ('uv',), (('radius', 'float', 'Radius'), ('width', 'float', 'Width'), ('strength', 'float', 'Strength'))),
    48: ('ImageDepthFade', 'Image Depth Fade', ('uv',), (('fadeDistance', 'float', 'Fade Distance'),)),
    49: ('ImageCameraFade', 'Image Camera Fade', ('uv',), (('fadeStart', 'float', 'Fade Start'), ('fadeLength', 'float', 'Fade Length'))),
    50: ('ImageLodFade', 'Image Lod Fade', (), ()),
}
GEOMETRY = {
    -1: ('GeometryShape', 'Geometry Shape', (), (('shape', 'string', 'Shape'), ('segmentsU', 'int', 'U segments'), ('segmentsV', 'int', 'V segments'), ('size', 'vector3', 'Size'), ('innerRadius', 'float', 'Inner radius ratio'), ('sweepDegrees', 'float', 'Sweep'), ('turns', 'float', 'Turns'), ('tubeRadius', 'float', 'Tube radius'), ('capped', 'bool', 'Cap ends'), ('pivotMode', 'string', 'Pivot'), ('pivot', 'vector3', 'Pivot position'), ('pivotVertex', 'int', 'Source vertex index'))),
    0: ('GeometryTwist', 'Geometry Twist', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('angle', 'float', 'Angle'), ('speed', 'float', 'Speed'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    1: ('GeometryBend', 'Geometry Bend', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('angle', 'float', 'Angle'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    2: ('GeometryTaper', 'Geometry Taper', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('endScale', 'float', 'End Scale'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    3: ('GeometryWave', 'Geometry Wave', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('amplitude', 'float', 'Amplitude'), ('frequency', 'float', 'Frequency'), ('phase', 'float', 'Phase'), ('speed', 'float', 'Speed'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    4: ('GeometrySwirl', 'Geometry Swirl', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('angle', 'float', 'Angle'), ('radius', 'float', 'Radius'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    5: ('GeometryNoise', 'Geometry Noise', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('count', 'int', 'Octaves'), ('seed', 'int', 'Seed'), ('amplitude', 'float', 'Amplitude'), ('frequency', 'float', 'Frequency'), ('phase', 'float', 'Phase'), ('speed', 'float', 'Speed'), ('roughness', 'float', 'Roughness'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    6: ('GeometryRound', 'Geometry Round', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('blend', 'float', 'Blend'), ('radius', 'float', 'Radius'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    7: ('GeometryInflate', 'Geometry Inflate', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('distance', 'float', 'Distance'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    8: ('GeometryTransform', 'Geometry Transform', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('translateX', 'float', 'Translate X'), ('translateY', 'float', 'Translate Y'), ('translateZ', 'float', 'Translate Z'), ('rotateX', 'float', 'Rotate X'), ('rotateY', 'float', 'Rotate Y'), ('rotateZ', 'float', 'Rotate Z'), ('scaleX', 'float', 'Scale X'), ('scaleY', 'float', 'Scale Y'), ('scaleZ', 'float', 'Scale Z'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    9: ('GeometryMirror', 'Geometry Mirror', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('keepOriginal', 'bool', 'Keep original'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    10: ('GeometryArray', 'Geometry Array', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('count', 'int', 'Count'), ('radial', 'bool', 'Radial array'), ('translateX', 'float', 'Translate X'), ('translateY', 'float', 'Translate Y'), ('translateZ', 'float', 'Translate Z'), ('rotateX', 'float', 'Rotate X'), ('rotateY', 'float', 'Rotate Y'), ('rotateZ', 'float', 'Rotate Z'), ('scaleX', 'float', 'Scale X'), ('scaleY', 'float', 'Scale Y'), ('scaleZ', 'float', 'Scale Z'), ('radius', 'float', 'Radius'), ('sweep', 'float', 'Sweep'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    11: ('GeometrySubdivide', 'Geometry Subdivide', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('count', 'int', 'Count'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
    12: ('GeometrySolidify', 'Geometry Solidify', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('thickness', 'float', 'Thickness'), ('offset', 'float', 'Offset'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
}
# </table>
SHAPES = ("Ribbon", "Slash", "Spiral", "Wave", "Ring", "Arc", "Disk", "Torus", "Cylinder", "Cone", "Flare", "Sphere",
          "Hemisphere", "Capsule", "Plane", "Box", "Cross", "Spike", "Leaf", "Swirl", "FlameRing", "DoubleHelix", "Coil", "Knot")
PIVOTS = ("Center", "Base", "Tip", "Origin", "Custom", "Start", "End", "Vertex")
CENTER = ("centerX", "centerY", "centerZ")
MODEL_DEFAULTS = {"shape": 14, "segmentsU": 32, "segmentsV": 8, "size": [1, 1, 1], "innerRadius": .6, "sweepDegrees": 360, "turns": 2,
                  "tubeRadius": .1, "capped": True, "pivotMode": 0, "pivot": [0, 0, 0], "pivotVertex": 0}
TOKEN = re.compile(r'[ \t\r\n]*(?:("(?:[^"\\]|\\.)*")|([{}\[\],:])|([^\s{}\[\],:"]+))', re.S)


class Refused(Exception):
    pass


class Value:
    """A JSON value with its place in the text. Objects hold {lower-case name: Value}, arrays [Value]."""
    def __init__(self, start, end, data):
        self.start, self.end, self.data = start, end, data

    def get(self, name):
        found = self.data.get(name.lower()) if isinstance(self.data, dict) else None
        return found if found is not None and found.data is not None else None

    def text(self, name):
        found = self.get(name)
        return found.data if found is not None and isinstance(found.data, str) else None

    def items(self, name):
        found = self.get(name)
        return found.data if found is not None and isinstance(found.data, list) else []

    def plain(self):
        if isinstance(self.data, dict):
            return {name: value.plain() for name, value in self.data.items()}
        return [value.plain() for value in self.data] if isinstance(self.data, list) else self.data


def parse(text):
    """The whole text as Values. The caller has checked that it is JSON."""
    position = 0

    def token():
        nonlocal position
        match = TOKEN.match(text, position)
        position = match.end()
        return match

    def value(match):
        mark = match.group(2)
        start = match.end() - len(match.group(1) or mark or match.group(3))
        if mark == "{":
            members, match = {}, token()
            while match.group(2) != "}":
                name = json.loads(match.group(1)).lower()
                token()
                members[name] = value(token())
                match = token()
                if match.group(2) == ",":
                    match = token()
            return Value(start, position, members)
        if mark == "[":
            elements, match = [], token()
            while match.group(2) != "]":
                elements.append(value(match))
                match = token()
                if match.group(2) == ",":
                    match = token()
            return Value(start, position, elements)
        return Value(start, position, json.loads(match.group(1) or match.group(3)))

    return value(token())


def guid(text):
    return str(uuid.UUID(text))


def stage_id(owner, stage):
    """ProceduralPixelGraph.StageId."""
    return str(uuid.UUID(bytes=hashlib.sha256(f"LiberaFx.ProceduralStage.v1:{guid(owner)}:{guid(stage)}".encode()).digest()[:16]))


def lower(data):
    if isinstance(data, dict):
        return {name[:1].lower() + name[1:]: lower(value) for name, value in data.items()}
    return [lower(value) for value in data] if isinstance(data, list) else data


def default_recipe(kind):
    if kind in MODEL:
        return {}
    if kind in MATERIAL:
        return {"operations": [{"id": SHARED + "14", "kind": 30, "values": [0] * 12}], "outputRegister": 1}
    return {"operations": [
        {"id": SHARED + "11", "kind": 5, "values": [.5, .5, 2] + [0] * 9},
        {"id": SHARED + "12", "kind": 25, "inputA": 1, "values": [0] * 12},
        {"id": SHARED + "13", "kind": 24, "inputA": 2, "values": [0] * 12}], "outputRegister": 3}


def parameter(name, kind, value):
    return {"Id": name, "Type": kind, "Value": value}


def whole(value, what):
    if value != int(value):
        raise Refused(f"{what} is {value}, not a whole number")
    return int(value)


def places(nodes, edges):
    """ProceduralPixelGraph.Layout: right of what a node reads, and a wire over several columns keeps its row free."""
    index = {item["Id"]: number for number, item in enumerate(nodes)}
    sources = [[] for _ in nodes]
    for edge in edges:
        source, reads = index[edge["SourceNodeId"]], sources[index[edge["TargetNodeId"]]]
        if source not in reads:
            reads.append(source)
    count, column = len(nodes) - 1, []
    for reads in sources[:-1]:
        column.append(max((column[source] + 1 for source in reads), default=0))
    column.append(max(column) + 1)
    row = {}
    for node in sorted(range(count + 1), key=lambda number: (column[number], number)):
        first = row[sources[node][0]] if sources[node] else 0
        passing = [row[source] for source in row if column[source] < column[node] and any(
            target != node and column[target] > column[node] and source in sources[target] for target in range(count + 1))]

        def cost(at):
            behind = sum(any(row[other] == at and column[source] < column[other] < column[node] for other in row)
                         for source in sources[node])
            return abs(at - first) + (count + 1) * (passing.count(at) + behind)
        taken = {row[other] for other in row if column[other] == column[node]}
        row[node] = min((at for at in range(2 * count + 2) if at not in taken), key=cost)
    return [(80 + 300 * column[number], 80 + 280 * row[number]) for number in range(count + 1)]


def wire(source, target, port):
    return {"SourceNodeId": source, "TargetNodeId": target, "TargetPortId": port, "SourcePortId": "value"}


def node(identity, kind, name, port, parameters, x=0, y=0):
    return {"Id": identity, "Kind": kind, "Name": name, "X": x, "Y": y, "PortType": port,
            "PortCategory": "Parameter", "Curve": None, "ChildGraph": None, "Parameters": parameters,
            "GroupAsset": None, "IsPolymorphic": False, "GroupOverrides": None, "SignalKeys": None}


def model_graph(recipe, owner, wired):
    """ProceduralGeometryGraph.FromRecipe: the shape, its modifiers in order, and the result in one row."""
    if recipe.get("animatedBase"):
        raise Refused("its shape is marked as animated, which no preview could set")
    # A recipe without a shape number was read as a Cross.
    shape = {**MODEL_DEFAULTS, **({"shape": 16} if recipe else {}), **recipe}
    shape["shape"], shape["pivotMode"] = SHAPES[shape["shape"]], PIVOTS[shape["pivotMode"]]
    line = [(stage_id(owner, SHARED + "fe"), GEOMETRY[-1][0], GEOMETRY[-1][1],
             [parameter(name, kind, shape[name]) for name, kind, _ in GEOMETRY[-1][3]])]
    for modifier in recipe.get("modifiers") or []:
        definition, values, flags = GEOMETRY.get(modifier.get("kind", 0)), modifier["values"], modifier.get("flags", 1)
        if definition is None or len(values) != 16:
            raise Refused(f"unknown modifier kind {modifier.get('kind')}")
        node_kind, node_name, _, items = definition
        parameters, at, exposed = [], 0, []
        for name, kind, label in items:
            if name in ("enabled", "customPivot", "radial", "keepOriginal", "animated"):
                value = bool(flags & {"enabled": 1, "customPivot": 2, "radial": 4, "keepOriginal": 8, "animated": 16}[name])
            elif name == "axis":
                value = "XYZ"[modifier.get("axis", 1)]
            elif name == "count":
                value = modifier.get("count", 1)
            elif name == "seed":
                seed = modifier.get("seed", 1)
                value = seed - (1 << 32) if seed >= 1 << 31 else seed
            else:
                index = 12 + CENTER.index(name) if name in CENTER else at
                at += name not in CENTER
                if (guid(modifier["id"]), index) in wired:
                    exposed.append(name)
                value = values[index]
            parameters.append(parameter(name, kind, value))
        if exposed:
            parameters.append(parameter("exposed", "string", ",".join(exposed)))
        line.append((stage_id(owner, modifier["id"]), node_kind,
                     (modifier.get("name") or "").strip() and modifier["name"] or node_name, parameters))
    line.append((stage_id(owner, RESULT), "GeometryResult", "Geometry Result", []))
    return {"Nodes": [node(identity, kind, name, "Geometry", parameters, 80 + 300 * index + 100 * (index > 0), 80)
                      for index, (identity, kind, name, parameters) in enumerate(line)],
            "Connections": [wire(before[0], after[0], "geometry") for before, after in zip(line, line[1:])]}


def graph_of(recipe, owner, wired):
    """ProceduralPixelGraph.FromRecipe, with every stage id made the owner's own. `wired`: the (stage, value) pins to expose."""
    operations = recipe.get("operations") or []
    ids = [stage_id(owner, operation["id"]) for operation in operations]
    nodes, edges = [], []

    for index, operation in enumerate(operations):
        kind, values = operation["kind"], operation["values"]
        definition = NODES.get(kind)
        if definition is None or len(values) != 12:
            raise Refused(f"unknown stage kind {kind}")
        node_kind, node_name, inputs, items = definition
        registers = [operation.get("inputA", 0), operation.get("inputB", 0)]
        registers += values[:1] if kind == COMPOSE3 else values[:2] if kind == COMPOSE4 else []
        for port, source in zip(inputs, registers):
            source = whole(source, "an input")
            if source > index:
                raise Refused("a stage reads a later stage")
            if source:
                edges.append(wire(ids[source - 1], ids[index], port))
        parameters, at, exposed = [], 0, []
        for name, kind_name, label in items:
            if name == "seed":
                seed = operation.get("seed", 1)
                value = seed - (1 << 32) if seed >= 1 << 31 else seed
            elif name == "parameterName":
                value = operation.get("parameterName") or ""
            elif name == "parameterWidth":
                value = operation.get("parameterWidth", 1)
            elif name == "link":
                value = guid(operation["id"])     # renderer links name the parameter by its old stage id
            elif kind_name == "vector4":
                value, at = values[at:at + 4], at + 4
            else:
                if (guid(operation["id"]), at) in wired:
                    exposed.append(name)
                value, at = whole(values[at], label) if kind_name == "int" else values[at], at + 1
            parameters.append(parameter(name, kind_name, value))
        if exposed:
            parameters.append(parameter("exposed", "string", ",".join(exposed)))
        nodes.append(node(ids[index], node_kind, (operation.get("name") or "").strip() and operation["name"] or node_name,
                          "FloatX4", parameters))

    output, parameters = recipe.get("outputRegister", 0), []
    if not 1 <= output <= len(ids):
        raise Refused("the output stage is missing")
    result = stage_id(owner, RESULT)
    edges.append(wire(ids[output - 1], result, "color"))
    if recipe.get("outputChannels"):
        parameters.append(parameter("channels", "bool", True))
        for lane, channel in zip("rgba", recipe["outputChannels"]):
            if channel.get("register"):
                edges.append(wire(ids[channel["register"] - 1], result, lane))
            parameters.append(parameter(lane + "Component", "int", channel.get("channel", 0)))
            parameters.append(parameter(lane + "Constant", "float", channel.get("constant", 0)))
    nodes.append(node(result, "ImageResult", "Image Result", "FloatX4", parameters))
    for item, (x, y) in zip(nodes, places(nodes, edges)):
        item["X"], item["Y"] = x, y
    return {"Nodes": nodes, "Connections": edges}


def attribute_key(name):
    """ParticleAbi.AttributeKey of an attribute that was saved without a key."""
    return hashlib.sha256(f"LiberaGpu.Attribute.v1:{name}".encode()).hexdigest()[:32]


def attribute_keys(particle):
    """{attribute name: saved key} of a GPU Particle."""
    for item in particle.items("parameters"):
        if item.text("id") == "gpuState" and item.get("value") is not None:
            state = item.get("value")
            program = (parse(state.data) if isinstance(state.data, str) else state).get("program")
            return {entry.text("id"): uuid.UUID(entry.text("key")).hex for entry in (program.items("attributes") if program else [])
                    if entry.text("id") and entry.text("key") and uuid.UUID(entry.text("key")).int}
    return {}


class Converter:
    def __init__(self, text, drop_history):
        self.text, self.edits, self.count = text, [], 0
        self.drop_history = drop_history
        self.newline = "\r\n" if "\r\n" in text else "\n"

    def run(self):
        self.visit(parse(self.text))
        for start, end, new in sorted(self.edits, reverse=True):
            self.text = self.text[:start] + new + self.text[end:]
        return self.text, self.count

    def visit(self, value):
        if isinstance(value.data, list):
            for element in value.data:
                self.visit(element)
        elif isinstance(value.data, dict):
            if value.items("archives"):
                self.history(value)
            elif "nodes" in value.data and "connections" in value.data:
                self.document(value)
            else:
                for member in value.data.values():
                    self.visit(member)

    def history(self, history):
        """A history with compressed steps: only the step the document is at can stay."""
        current = next((entry for entry in history.items("entries") if entry.text("id") == history.text("currentNodeId")), None)
        if not self.drop_history:
            raise Refused("its edit history has compressed steps. Convert it with --drop-history, which forgets the undo steps")
        if current is None or current.get("state") is None:
            raise Refused("the current step of its edit history is compressed. Make one edit in the version that saved it, and save")
        self.visit(current)
        for name in ("parentId", "preferredChildId"):
            if current.get(name) is not None:
                self.replace(current.get(name), None)
        self.replace(history.get("rootId"), current.text("id"))
        self.replace(history.get("archives"), [])
        entries = history.items("entries")
        for index, entry in enumerate(entries):
            if entry is not current:
                # With the comma after it; the last entry's comma goes with the kept or removed one before it.
                after = entries[index + 1].start if index + 1 < len(entries) else entry.end
                before = entries[index - 1].end if index + 1 == len(entries) and entries[index - 1] is current else entry.start
                self.edits.append((before, after, ""))

    def document(self, graph):
        """One document state: a graph and the graphs inside it. Node ids are unique in it."""
        self.graph(graph)
        for nested in [member for name, member in graph.data.items() if name not in ("nodes", "connections")]:
            self.visit(nested)

    def graph(self, graph, keys=None, gpu=False):
        """`keys`: the saved keys of the attributes of the GPU Particle this graph is in; `gpu`: it is the graph of its renderer."""
        owners, pins = {}, {}
        for edge in graph.items("connections"):
            match = WIRE.match(edge.text("targetPortId") or "")
            if match and edge.text("targetNodeId"):
                pins.setdefault(guid(edge.text("targetNodeId")), set()).add((guid(match.group(1)), int(match.group(2))))
        for node in graph.items("nodes"):
            kind = node.text("kind")
            if kind in TEXTURE | MATERIAL | MODEL:
                owners[guid(node.text("id"))] = self.owner(node, kind, pins.get(guid(node.text("id")), set()))
            elif gpu and kind in PARTICLE_CUSTOM:
                self.particle_custom(node)
            else:
                inner = attribute_keys(node) if kind in GPU_PARTICLE else keys
                if kind in GPU_RENDERERS:
                    self.material_links(node, inner or {})
                if node.get("childGraph") is not None:
                    self.graph(node.get("childGraph"), inner, gpu or kind in GPU_RENDERERS)
        for edge in graph.items("connections"):
            target, port = edge.text("targetNodeId"), edge.text("targetPortId")
            if not target or not port or not port.startswith("stage_") or guid(target) not in owners:
                continue
            match = WIRE.match(port)
            if not match:
                raise Refused(f"the wire to '{port}' is in a form older than this script knows")
            new = owners[guid(target)].get(guid(match.group(1)))
            if new:
                self.replace(edge.get("targetPortId"), f"stage_{uuid.UUID(new).hex}_p{match.group(2)}")

    def particle_custom(self, node):
        saved = [item.plain() for item in node.items("parameters")]
        values = {item["id"]: item["value"] for item in saved}
        if "attribute" in values:
            return
        slot = whole(values.get("slot", 0), "a custom slot")
        if not 0 <= slot <= 2:
            raise Refused(f"'{node.text('name')}' reads custom slot {slot}; a GPU particle had the slots 0 to 2")
        self.count += 1
        self.member(node, "parameters", [parameter(item["id"], item["type"], item["value"]) for item in saved if item["id"] != "slot"] +
                    [parameter("attribute", "string", f"Custom{slot}"), parameter("type", "string", "Float")])

    def material_links(self, node, keys):
        for item in node.items("parameters"):
            if item.text("id") != "particleMaterialBindings" or not item.text("value"):
                continue
            links = [lower(link) for link in json.loads(item.text("value"))]
            numbers = [link for link in links if link.get("attribute") == "Custom"]
            for link in numbers:
                components = link.get("components") or "X"
                slots = {link.get("slot", 0) + "XYZW".index(lane) for lane in components}
                if len(slots) != 1 or not slots <= {0, 1, 2}:
                    raise Refused(f"a material link of '{node.text('name')}' takes several custom values at once (slot {link.get('slot', 0)}, "
                                  f"{components}). Clear that link in the version that saved it, and link one Float2 or Float3 attribute after the conversion")
                slot = slots.pop()
                link.update(attribute=f"GpuCustom:{keys.get(f'Custom{slot}') or attribute_key(f'Custom{slot}')}", slot=slot,
                            components="X" * len(components))
            if numbers:
                self.count += 1
                self.replace(item.get("value"), json.dumps(links, separators=(",", ":"), ensure_ascii=False))

    def owner(self, node, kind, wired):
        """Converts one node; `wired` are its stage pins with a wire. The result maps its old stage ids to the new node ids."""
        identity = guid(node.text("id"))
        saved = {item.text("id"): item for item in node.items("parameters")}
        state = saved["proceduralState"].get("value") if "proceduralState" in saved else None
        recipe = lower(json.loads(state.data)) if state is not None and state.data else default_recipe(kind)
        stages = (recipe.get("modifiers") or []) if kind in MODEL else recipe["operations"]
        ids = {guid(stage["id"]): stage_id(identity, stage["id"]) for stage in stages}
        edited = "proceduralState" in saved or any(name.startswith("stage_") for name in saved)
        if not edited and (node.get("childGraph") is not None or not wired & {(stage, value) for stage in ids for value in range(12)}):
            # Converted before, or never edited: the editor gives it the default graph when it opens the file.
            return {}
        if node.get("childGraph") is not None:
            raise Refused(f"'{node.text('name')}' has both a stage list and a graph")
        for stage in stages:
            for block in range(4 if kind in MODEL else 3):
                override = saved.get(f"stage_{uuid.UUID(stage['id']).hex}_{block}")
                if override is not None:
                    stage["values"][block * 4:block * 4 + 4] = override.get("value").plain()
        child = (model_graph if kind in MODEL else graph_of)(recipe, identity, wired)
        parameters = [parameter(item.text("id"), item.text("type"), item.get("value").plain())
                      for name, item in saved.items() if name != "proceduralState" and not name.startswith("stage_")]
        if kind not in MODEL:
            parameters.append(parameter("resolution", "int", recipe.get("resolution", 256)))
        if kind in MATERIAL:
            parameters += [parameter("blend", "string", recipe.get("blend", "alpha")),
                           parameter("emission", "float", recipe.get("emission", 1)),
                           parameter("doubleSided", "bool", recipe.get("doubleSided", True))]
        self.count += 1
        self.replace(node.get("parameters"), parameters)
        self.member(node, "childGraph", child)
        return ids

    def member(self, node, name, data):
        """Sets a member of a node; a new one goes before the node's kind."""
        slot = node.data.get(name.lower())
        if slot is not None:
            self.replace(slot, data)
        else:
            key = self.text.rfind('"', 0, self.text.rfind('"', 0, node.get("kind").start))
            break_before = self.text[self.text.rfind("\n", 0, key) + 1:key] if "\n" in self.text else ""
            separator = "," + (self.newline + break_before if break_before.strip() == "" and "\n" in self.text else "")
            self.edits.append((key, key, f'"{name[0].upper() + name[1:]}": ' + self.write(data, key) + separator))

    def replace(self, value, data):
        self.edits.append((value.start, value.end, self.write(data, value.start)))

    def write(self, data, at):
        """JSON in the file's own layout: indented like the line it goes into, or on one line as the file is."""
        if "\n" not in self.text:
            return json.dumps(data, separators=(",", ":"))
        line = self.text[self.text.rfind("\n", 0, at) + 1:at]
        indent = line[:len(line) - len(line.lstrip())]
        return json.dumps(data, indent=2).replace("\n", self.newline + indent)


class Blending(Converter):
    """#342. Runs on the text the Converter above wrote, so every material has its new form."""
    def __init__(self, text, drop_history):
        super().__init__(text, drop_history)
        self.notes = []

    def graph(self, graph):
        """`graph` holds the particle and Direct Draw nodes, and the materials wired to them; the cards are one level down."""
        nodes = {guid(node.text("id")): node for node in graph.items("nodes")}
        edges = [edge for edge in graph.items("connections") if edge.text("sourceNodeId") and edge.text("targetNodeId")]
        glows, added_nodes, added_edges, plain = {}, [], [], {}
        for identity, node in nodes.items():
            child = node.get("childGraph")
            if child is None:
                continue
            for card, pin, additive in self.cards(node, child):
                self.count += 1
                if not additive:
                    continue
                edge = next((item for item in edges if pin and guid(item.text("targetNodeId")) == identity and
                             item.text("targetPortId") == "cpu:" + pin), None)
                if edge is None:
                    self.unwired(child, card, identity, pin, added_nodes, added_edges, plain)
                    continue
                source = self.source(nodes, edges, edge)
                kind = source.text("kind") if source is not None else None
                if kind in MATERIAL:
                    glows.setdefault(guid(source.text("id")), []).append(edge)
                elif kind != "EngineMaterial" and kind != ENGINE_MATERIAL:
                    self.notes.append(f"'{node.text('name')}' was additive: set the blending of its material by hand")
            self.graph(child)
        for identity, uses in glows.items():
            self.glow(nodes[identity], uses, [edge for edge in edges if guid(edge.text("sourceNodeId")) == identity],
                      [edge for edge in edges if guid(edge.text("targetNodeId")) == identity], added_nodes, added_edges)
        self.append(graph.get("nodes"), added_nodes)
        self.append(graph.get("connections"), added_edges)

    def cards(self, node, child):
        """The cards of a node that still have the setting, their Material pin and the setting's value. Removes it."""
        for card in child.items("nodes"):
            name = {**dict.fromkeys(SPRITE_CARD, "blendMode"), **dict.fromkeys(RIBBON_CARD, "additive")}.get(card.text("kind"))
            saved = next((item for item in card.items("parameters") if item.text("id") == name), None) if name else None
            if saved is not None:
                self.remove(card.get("parameters"), [saved])
                value = saved.get("value")
                yield card, self.pin(child, card), value is not None and value.data in (True, "Additive")
        state = next((item.get("value") for item in node.items("parameters") if item.text("id") == "gpuState"), None)
        if state is None:
            return
        inside = parse(state.data) if isinstance(state.data, str) else state
        settings = inside.get("rendererSettings")
        for flow, step in (settings.data if settings is not None else {}).items():
            material = step.get("material")
            if material is None or material.data != "builtin:default-sprite-additive":
                continue
            card = next((card for card in child.items("nodes") if card.text("kind") in GPU_SPRITE_CARD and any(
                item.text("id") == "flowId" and (item.text("value") or "").lower() == flow for item in card.items("parameters"))), None)
            if not isinstance(state.data, str):
                self.replace(material, "builtin:default-sprite-alpha")
            pin = self.pin(child, card) if card is not None else None
            if pin is None:
                # The editor adds the missing card when it opens the file, and wires it to the pin of this id (GpuRenderGraph.Id).
                program = inside.get("program")
                flow = next((item.text("id") for item in program.items("flow") if (item.text("id") or "").lower() == flow), flow)
                pin = str(uuid.UUID(bytes=hashlib.sha256(f"LiberaFx.GpuRenderer.v1:{guid(node.text('id'))}:{flow}:material".encode()).digest()[:16]))
                if all(guid(item.text("id")) != pin for item in child.items("nodes")):
                    self.append(child.get("nodes"), [new_node(pin, "CpuParticleInputMaterial", "Particle Input Material", "Material", [])])
            yield card, pin, True
        if isinstance(state.data, str) and "builtin:default-sprite-additive" in state.data:
            self.replace(state, state.data.replace("builtin:default-sprite-additive", "builtin:default-sprite-alpha"))

    @staticmethod
    def pin(child, card):
        """The renderer input node that feeds the card's Material."""
        return next((guid(edge.text("sourceNodeId")) for edge in child.items("connections")
                     if edge.text("targetPortId") == "material" and edge.text("targetNodeId") and
                     guid(edge.text("targetNodeId")) == guid(card.text("id"))), None)

    @staticmethod
    def source(nodes, edges, edge):
        """The node a wire comes from, through reroutes."""
        for _ in nodes:
            node = nodes.get(guid(edge.text("sourceNodeId")))
            if node is None or "Reroute" not in (node.text("kind") or ""):
                return node
            if node.text("kind") == "NamedRerouteUsage":
                def named(item):
                    return next((value.text("value") for value in item.items("parameters") if value.text("id") == "name"), None)
                node = next((item for item in nodes.values() if item.text("kind") == "NamedRerouteDeclaration" and
                             named(item) == named(node)), node)
            edge = next((item for item in edges if guid(item.text("targetNodeId")) == guid(node.text("id"))), None)
            if edge is None:
                return None
        return None

    def glow(self, material, uses, outgoing, incoming, added_nodes, added_edges):
        uses = list(dict.fromkeys(uses))     # one input may feed two cards
        saved = next((item for item in material.items("parameters") if item.text("id") == "blend"), None)
        if saved is not None and saved.text("value") == "additive":
            return
        if all(edge in uses for edge in outgoing):
            if saved is not None:
                self.replace(saved.get("value"), "additive")
            elif material.get("parameters") is not None:
                self.append(material.get("parameters"), [parameter("blend", "string", "additive")])
            elif "parameters" in material.data:
                self.replace(material.data["parameters"], [parameter("blend", "string", "additive")])
            else:
                end = material.data["id"].end
                self.edits.append((end, end, ', "Parameters": ' + self.write([parameter("blend", "string", "additive")], end)))
            return
        # Something else uses the material too and keeps its look: these cards get a copy.
        copy = json.loads(self.text[material.start:material.end])
        names = {name.lower(): name for name in copy}
        copy[names.get("parameters", "Parameters")] = [item for item in copy.get(names.get("parameters"), None) or []
            if {key.lower(): value for key, value in item.items()}.get("id") != "blend"] + [parameter("blend", "string", "additive")]
        copy[names["name"]] += " (additive)"
        copy[names["y"]] = copy[names["y"]] + 260 if "y" in names else 0
        identities = {}

        def collect(node):
            identities[guid(node.text("id"))] = own_id("copy", node.text("id"))
            for inner in node.get("childGraph").items("nodes") if node.get("childGraph") is not None else []:
                collect(inner)

        def renamed(data):
            if isinstance(data, dict):
                return {name: identities.get(guid(value), value) if name.lower() in ("id", "sourcenodeid", "targetnodeid") and
                        isinstance(value, str) and GUID.match(value) else port(value) if name.lower() == "targetportid" else renamed(value)
                        for name, value in data.items()}
            return [renamed(value) for value in data] if isinstance(data, list) else data

        def port(name):
            match = WIRE.match(name) if isinstance(name, str) else None
            return f"stage_{uuid.UUID(identities[guid(match.group(1))]).hex}_p{match.group(2)}" if match and guid(match.group(1)) in identities else name
        collect(material)
        added_nodes.append(renamed(copy))
        for edge in incoming:
            added_edges.append(renamed(json.loads(self.text[edge.start:edge.end])))
        for edge in uses:
            # The card's own wire; a reroute on the way may lead to others.
            self.replace(edge.get("sourceNodeId"), identities[guid(material.text("id"))])
            if edge.get("sourcePortId") is not None:
                self.replace(edge.get("sourcePortId"), "value")

    def unwired(self, child, card, owner, pin, added_nodes, added_edges, plain):
        """A card that drew the built-in square additively: a plain white additive Procedural Material does the same."""
        values = {item.text("id"): item for item in (card.items("parameters") if card is not None else [])}
        distance, start, length = (values[name].get("value").data if name in values and values[name].get("value") is not None else 0
                                   for name in ("softDistance", "cameraFadeStart", "cameraFadeLength"))
        if distance or length:
            for name in ("softDistance", "cameraFadeStart", "cameraFadeLength"):
                if name in values:
                    self.replace(values[name].get("value"), 0)
        seed = card.text("id") if card is not None else pin
        if pin is None:
            pin = own_id("pin", card.text("id"))
            self.append(child.get("nodes"), [new_node(pin, "CpuParticleInputMaterial", "Particle Input Material", "Material", [])])
            self.append(child.get("connections"), [{"SourceNodeId": pin, "TargetNodeId": guid(card.text("id")),
                                                    "TargetPortId": "material", "SourcePortId": "value"}])
        fades = (distance, start if length else 0, length)
        if fades not in plain:
            identity = plain[fades] = own_id("plain", seed)
            operations, output = [{"id": SHARED + "31", "kind": 1, "values": [1] * 4 + [0] * 8}], 1
            for kind, numbers in ((48, [distance]), (49, [start, length])) if distance or length else ():
                if not numbers[-1]:
                    continue
                operations.append({"id": SHARED + f"{kind}", "kind": kind, "values": numbers + [0] * (12 - len(numbers))})
                operations.append({"id": SHARED + f"{kind + 10}", "kind": 29, "inputA": output, "inputB": len(operations), "values": [0] * 12})
                output = len(operations)
            node = new_node(identity, "ProceduralMaterial", "Plain additive material", "Material", [parameter("blend", "string", "additive")])
            node["ChildGraph"] = graph_of({"operations": operations, "outputRegister": output}, identity, set())
            node["X"], node["Y"] = -320, 260 * len(plain)
            added_nodes.append(node)
        added_edges.append({"SourceNodeId": plain[fades], "TargetNodeId": owner, "TargetPortId": "cpu:" + pin, "SourcePortId": "value"})

    def remove(self, values, gone):
        items = values.data
        kept = [item for item in items if item not in gone]
        if not kept:
            self.replace(values, [])
            return
        for index, item in enumerate(items):
            if item not in gone:
                continue
            after = items[index + 1].start if index + 1 < len(items) else None
            self.edits.append((item.start, after, "") if after is not None else (items[index - 1].end, item.end, ""))

    def append(self, values, new):
        if not new:
            return
        if not values.data:
            self.replace(values, new)
            return
        last = values.data[-1]
        line = self.text[self.text.rfind("\n", 0, last.start) + 1:last.start]
        separator = "," + (self.newline + line if "\n" in self.text and not line.strip() else "")
        self.edits.append((last.end, last.end, "".join(separator + self.write(item, last.start) for item in new)))


# #357: the old image noises and the kind of Noise that takes their place (None: Curl Noise).
OLD_NOISES = {"ImageValueNoise": "value", "ImageGradientNoise": "perlin", "ImageCellular": "worleyF1",
              "ImageCellEdges": "worleyF2MinusF1", "ImageFractal": "fbm", "ImageRidged": "ridged", "ImageCurl": None}
OLD_NOISES.update({f"89e9b18d-9ea2-48c0-bb26-a891000000{number:02x}": kind for number, kind in enumerate(list(OLD_NOISES.values()), 9)})


def turns(across, up):
    """Whole turns and seconds that move a picture about as fast as these widths and heights in a second."""
    if not across and not up:
        return 0, 0, 10
    if not across or not up:
        rate = across or up
        return (1 if across > 0 else -1 if across else 0), (1 if up > 0 else -1 if up else 0), round(1 / abs(rate), 2) or .01
    best = None
    for a, b in sorted(((a, b) for a in range(1, 13) for b in range(1, 13)), key=sum):
        seconds = (a / abs(across) + b / abs(up)) / 2
        error = abs(a / seconds / abs(across) - 1)
        if best is None or error < best[0]:
            best = error, a, b, seconds
        if error < .025:
            break
    _, a, b, seconds = best
    return a if across > 0 else -a, b if up > 0 else -b, round(seconds, 2) or .01


class Noises(Blending):
    """#357. The six old noises and Curl become Noise and Curl Noise. Runs on the text of the converters above."""
    def graph(self, graph):
        nodes = {guid(node.text("id")): node for node in graph.items("nodes")}
        edges = [edge for edge in graph.items("connections") if edge.text("sourceNodeId") and edge.text("targetNodeId")]
        for node in nodes.values():
            if node.get("childGraph") is not None:
                inner = {guid(item.text("id")) for item in node.get("childGraph").items("nodes") if item.text("kind") in OLD_NOISES}
                for edge in edges:
                    match = WIRE.match(edge.text("targetPortId") or "")
                    if match and guid(match.group(1)) in inner and match.group(2) in "23":
                        raise Refused(f"a wire sets the speed of a noise in '{node.text('name')}'. A noise now moves by whole turns in a "
                                      "number of seconds: take this wire away in the version that saved it, and set the turns after the conversion")
                self.graph(node.get("childGraph"))
        added_nodes, added_edges = [], []
        for identity, node in nodes.items():
            if node.text("kind") in OLD_NOISES:
                self.noise(identity, node, nodes, edges, added_nodes, added_edges)
        self.append(graph.get("nodes"), added_nodes)
        self.append(graph.get("connections"), added_edges)

    def noise(self, identity, node, nodes, edges, added_nodes, added_edges):
        kind = OLD_NOISES[node.text("kind")]
        old = {"frequencyU": 8, "frequencyV": 8, "speedU": .1, "speedV": .05, "octaves": 4, "roughness": .5, "seed": 1, "exposed": ""}
        old.update({item.text("id"): item.get("value").plain() for item in node.items("parameters")})
        old["octaves"] = min(8, max(1, int(old["octaves"])))
        # The layers of Fractal and Ridged were value noise, now they are Perlin noise: 9 cells of it have the grain of 16 (measured).
        grain = 9 / 16 if kind in ("fbm", "ridged") else 1
        across, up = (max(1, int(old[name] * grain + .5)) for name in ("frequencyU", "frequencyV"))
        names = {"frequencyU": "scaleU", "frequencyV": "scaleV", "octaves": "octaves", "roughness": "gain"}
        exposed = [names[name] for name in old["exposed"].split(",") if name in names]
        if exposed and grain < 1 and set(exposed) & {"scaleU", "scaleV"}:
            self.notes.append("a wire or a pin sets the scale of a noise that was a Fractal or Ridged: about 9 / 16 of the old number gives the old grain")
        turn = turns(old["speedU"] / (old["frequencyU"] or 1), old["speedV"] / (old["frequencyV"] or 1))
        self.count += 1
        if node.text("name") in {name for _, name, *_ in NODES.values()}:
            self.replace(node.get("name"), "Image Noise" if kind else "Image Curl Noise")
        self.replace(node.get("kind"), "ImageNoise" if kind else "ImageCurlNoise")
        layers = [parameter("octaves", "int", old["octaves"] if kind else 1), parameter("gain", "float", old["roughness"])]
        self.member(node, "parameters", ([parameter("noise", "string", kind)] if kind else []) + [
            parameter("scaleU", "int", across), parameter("stretch", "bool", across != up or "scaleV" in exposed), parameter("scaleV", "int", up)] +
            (layers if kind in ("fbm", "ridged", None) else []) + [
            parameter("seed", "int", old["seed"]), parameter("turnsU", "int", turn[0]), parameter("turnsV", "int", turn[1]),
            parameter("seconds", "float", turn[2])] + ([parameter("exposed", "string", ",".join(exposed))] if exposed else []))
        if kind is None:
            self.notes.append("a Curl is now a Curl Noise, which stands still at 0.5 and is weaker: set the Center of what it moves to 0.5 and its Amplitude about 10 times as high")
            return
        readers = [edge for edge in edges if guid(edge.text("sourceNodeId")) == identity]
        if kind == "fbm":
            # Each old layer more made the picture greyer; the new one keeps its contrast. A ramp that reads the noise
            # gets its positions farther apart, everything else reads a ramp of greys.
            weights = [old["roughness"] ** layer for layer in range(old["octaves"])]
            contrast = min(1, .237 / .213 * sum(weight * weight for weight in weights) ** .5 / sum(weights))
            ramps = [edge for edge in readers if self.kind(nodes.get(guid(edge.text("targetNodeId")))) == "ImageColorRamp"]
            for ramp in {guid(edge.text("targetNodeId")): nodes[guid(edge.text("targetNodeId"))] for edge in ramps}.values():
                for name in ("lower", "upper"):
                    item = next((item for item in ramp.items("parameters") if item.text("id") == name), None)
                    if item is not None:
                        self.replace(item.get("value"), round(.5 + (item.get("value").data - .5) / contrast, 4))
                    elif contrast < 1:
                        raise Refused(f"the Color Ramp '{ramp.text('name')}' has no saved {name} position")
            readers = [edge for edge in readers if edge not in ramps]
            if not readers or contrast >= .95:
                return
            low, high = round(.5 - .365 * contrast, 3), round(.5 + .365 * contrast, 3)
            added = new_node(own_id("noise-contrast", identity), "ImageColorRamp", "Image Color Ramp", "FloatX4",
                             [parameter(name, "float", value) for name, value in zip([item[0] for item in NODES[27][3]], [low] * 4 + [high] * 4 + [0, 1])])
            added["X"], added["Y"] = (node.get("x").data if node.get("x") else 0) + 165, (node.get("y").data if node.get("y") else 0) + 120
            added_nodes.append(added)
            added_edges.append({"SourceNodeId": identity, "TargetNodeId": added["Id"], "TargetPortId": "a", "SourcePortId": "value"})
            for edge in readers:
                self.replace(edge.get("sourceNodeId"), added["Id"])

    @staticmethod
    def kind(node):
        """The name of an image node's kind, which some files write as a number."""
        kind = node.text("kind") if node is not None else None
        return next((name for number, (name, *_) in NODES.items() if kind == f"89e9b18d-9ea2-48c0-bb26-a891000000{number:02x}"), kind)


def own_id(purpose, text):
    """A new node id that is the same in every step of the edit history."""
    return str(uuid.UUID(bytes=hashlib.sha256(f"LiberaFx.Blending.v1:{purpose}:{guid(text)}".encode()).digest()[:16]))


def new_node(identity, kind, name, port_type, parameters):
    return {"Id": identity, "Kind": kind, "Name": name, "X": 0, "Y": 0, "PortType": port_type, "PortCategory": "Parameter",
            "Curve": None, "ChildGraph": None, "Parameters": parameters, "GroupAsset": None, "IsPolymorphic": False,
            "GroupOverrides": None, "SignalKeys": None}


def convert(data, drop_history=False):
    """The new bytes, the number of converted nodes and what is left to do by hand."""
    start = len(BOM) if data.startswith(BOM) else 0
    try:
        text = data[start:].decode("utf-8")
        json.loads(text)
    except (UnicodeDecodeError, json.JSONDecodeError, RecursionError) as problem:
        raise Refused(f"not a JSON file: {problem}")
    try:
        text, count = Converter(text, drop_history).run()
        blending = Blending(text, drop_history)
        text, cards = blending.run()
        noises = Noises(text, drop_history)
        text, changed = noises.run()
    except (KeyError, TypeError, ValueError, AttributeError, IndexError) as problem:
        raise Refused(f"a node is not in the saved form: {problem!r}")
    return data[:start] + text.encode("utf-8"), count + cards + changed, list(dict.fromkeys(blending.notes + noises.notes))


def files(paths):
    for path in map(pathlib.Path, paths):
        if path.is_file():
            yield path
        elif path.is_dir():
            for folder, _, names in os.walk(path, followlinks=False):
                yield from sorted(pathlib.Path(folder, name) for name in names if pathlib.Path(name).suffix.lower() in EXTENSIONS)
        else:
            raise SystemExit(f"{path}: no such file or folder")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+")
    parser.add_argument("--dry-run", action="store_true", help="list what would change and write nothing")
    parser.add_argument("--drop-history", action="store_true", help="forget the undo steps of files whose history is partly compressed")
    options = parser.parse_args()
    results, refused, total = [], 0, 0
    for file in files(options.paths):
        total += 1
        try:
            result, count, notes = convert(file.read_bytes(), options.drop_history)
            if count:
                results.append((file, result, count, notes))
        except Refused as problem:
            refused += 1
            print(f"{file}: {problem}", file=sys.stderr)
    for file, _, count, notes in results:
        print(f"{file}: {count} nodes")
        for note in notes:
            print(f"    {note}")
    if refused:
        print(f"{refused} of {total} files refused; nothing was written.", file=sys.stderr)
        return 1
    if not options.dry_run:
        for file, result, *_ in results:
            temporary = file.with_name(file.name + ".converting")
            with open(temporary, "xb") as stream:
                stream.write(result)
            os.replace(temporary, file)
    print(f"{len(results)} of {total} files {'would change' if options.dry_run else 'changed'}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
