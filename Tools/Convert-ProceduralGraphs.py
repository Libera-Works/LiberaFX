"""#114, #192: turns the stage list of every Procedural Texture, Material and Model in saved projects into its graph.

    python Tools/Convert-ProceduralGraphs.py [--dry-run] [--drop-history] <file or folder> ...

A folder is searched for .lfxproj, .lfxgroup and .lfxmodule files (not through links). Only these nodes change: the
"proceduralState" and "stage_..." parameters become a child graph and a few plain parameters, and the wires to their
stage pins get the new pin names. Only exposed values are pins now: the script exposes those with a wire. The saved
edit history is converted with the document. The script needs no other file. Every other byte, the line endings and a
byte order mark stay. Nodes that were never edited stay as they are. All files are checked before one is written: a file this script cannot convert stops the run. Running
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
    0: ('GeometryTwist', 'Geometry Twist', ('geometry',), (('enabled', 'bool', 'Enabled'), ('animated', 'bool', 'Animate values'), ('axis', 'string', 'Axis'), ('angle', 'float', 'Angle'), ('customPivot', 'bool', 'Use custom modifier center'), ('centerX', 'float', 'Center X'), ('centerY', 'float', 'Center Y'), ('centerZ', 'float', 'Center Z'))),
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

    def graph(self, graph):
        owners, pins = {}, {}
        for edge in graph.items("connections"):
            match = WIRE.match(edge.text("targetPortId") or "")
            if match and edge.text("targetNodeId"):
                pins.setdefault(guid(edge.text("targetNodeId")), set()).add((guid(match.group(1)), int(match.group(2))))
        for node in graph.items("nodes"):
            kind = node.text("kind")
            if kind in TEXTURE | MATERIAL | MODEL:
                owners[guid(node.text("id"))] = self.owner(node, kind, pins.get(guid(node.text("id")), set()))
            elif node.get("childGraph") is not None:
                self.graph(node.get("childGraph"))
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
        old = node.get("parameters")
        self.replace(old, parameters)
        slot = node.data.get("childgraph")
        if slot is not None:
            self.replace(slot, child)
        else:
            key = self.text.rfind('"', 0, self.text.rfind('"', 0, old.start))
            break_before = self.text[self.text.rfind("\n", 0, key) + 1:key] if "\n" in self.text else ""
            separator = "," + (self.newline + break_before if break_before.strip() == "" and "\n" in self.text else "")
            self.edits.append((key, key, '"ChildGraph": ' + self.write(child, key) + separator))
        return ids

    def replace(self, value, data):
        self.edits.append((value.start, value.end, self.write(data, value.start)))

    def write(self, data, at):
        """JSON in the file's own layout: indented like the line it goes into, or on one line as the file is."""
        if "\n" not in self.text:
            return json.dumps(data, separators=(",", ":"))
        line = self.text[self.text.rfind("\n", 0, at) + 1:at]
        indent = line[:len(line) - len(line.lstrip())]
        return json.dumps(data, indent=2).replace("\n", self.newline + indent)


def convert(data, drop_history=False):
    """The new bytes and the number of converted nodes."""
    start = len(BOM) if data.startswith(BOM) else 0
    try:
        text = data[start:].decode("utf-8")
        json.loads(text)
    except (UnicodeDecodeError, json.JSONDecodeError, RecursionError) as problem:
        raise Refused(f"not a JSON file: {problem}")
    try:
        text, count = Converter(text, drop_history).run()
    except (KeyError, TypeError, ValueError, AttributeError, IndexError) as problem:
        raise Refused(f"a Procedural Texture, Material or Model is not in the saved form: {problem!r}")
    return data[:start] + text.encode("utf-8"), count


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
            result, count = convert(file.read_bytes(), options.drop_history)
            if count:
                results.append((file, result, count))
        except Refused as problem:
            refused += 1
            print(f"{file}: {problem}", file=sys.stderr)
    for file, _, count in results:
        print(f"{file}: {count} nodes")
    if refused:
        print(f"{refused} of {total} files refused; nothing was written.", file=sys.stderr)
        return 1
    if not options.dry_run:
        for file, result, _ in results:
            temporary = file.with_name(file.name + ".converting")
            with open(temporary, "xb") as stream:
                stream.write(result)
            os.replace(temporary, file)
    print(f"{len(results)} of {total} files {'would change' if options.dry_run else 'changed'}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
