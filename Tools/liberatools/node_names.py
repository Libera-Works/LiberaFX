"""#648: the places in Editor/ and Converter/ that name a standard node (Tools/Test-NodeNames.py explains the rule and the limit).

A place is one occurrence in the code. Comments and translation keys are no places. Forms:
  text      "CpuParticle": the whole text is the kind of a node (also "LiberaFx.CpuParticle")
  member    GraphNodeKind.Multiply, or a constant with the kind in it: RenderGraphSchema.OutputKind
  constant  the text inside the declaration of such a constant
  pattern   StartsWith("Image"), $"LerpVector{width}", "Image" + name: one place for several nodes
  id        the type id of a node, or the common part of the ids of several
  operator  GpuOp.Multiply, "libera.nodes.gpu/Multiply": the operators of the built-in packs
Counted apart, not in the sum: generated files, tests, samples, PixelStepKind and VfxOpcode (the numbers of instructions).
"""
import bisect
import collections
import json
import pathlib
import re
import subprocess

from .cs_source import lex

LIMIT = 'Tools/node-names.json'

PORT = {"Float", "FloatX2", "FloatX3", "FloatX4", "Bool", "Int32", "Signal", "Color"}        # kinds that are the names of port types too
# Texts that are the same word and no node, read by hand. File name -> words.
NOT_A_NODE = {
    "ColorRampView.cs": "Add", "DockFactory.cs": "Log", "FbxPoints.cs": "Sign", "GlobalGameIoFiles.cs": "Transform", "LogWindow.axaml.cs": "Log",
    "MainWindow.axaml.cs": "Log", "NodeAvailability.cs": "Comment", "NumberDrag.cs": "Step", "ParticleAttributesView.cs": "Add",
    "PreviewReport.cs": "Delay Divide", "ProceduralWorkspaceView.cs": "Add", "RenderTargets.cs": "Add Max Multiply", "GraphNodeViewModel.Seconds.cs": "Delay",
    "WindowLayoutPresetStore.cs": "Log", "VariableSchema.cs": "Variable", "VariableLowering.cs": "Variable",
}
# The compiler's own cards: docs/design/nodes-out-of-the-body.md 3.3. Their names may stand in the code.
OWN_CARD = re.compile(r"^(GraphGroup|SpawnableGroup|Comment|Reroute|NamedReroute\w*|GroupInput\w*|GroupOutput\w*|SpawnInput\w*|SpawnOutput\w*|InputProperty|InputSignal|OutputProperty|OutputSignal|InstanceInput\w*|InstanceOutput\w*|\w*Layer|CpuParticleInput\w*|CpuParticleOutput\w*|GameIo\w*|CurrentCamera|OwnerMatrix|Variable|(Set|Read)Variable"
 r"|(Cpu|Gpu)Particle|CpuParticle(Spawn|Update|StageEvent|AttributesInput|AttributesOutput)|ParticleEmission|EmissionStart|DirectDraw|Fluid[23]D|Procedural(Texture|Material|Model|Geometry|PointSet)|ImageResult|GeometryResult|TopologyOutput|RenderOutput|PreviewCopy"
 r"|OnStart|OnDestroy|OwnerDestroy|LifeTime|Instance(Remaining|NormalizedAge|Age)|Signal|Delay|Sequence|Branch|Float(X[234]?)?|Bool|Int32|Color|FinishState\w*)$")
# A port type is a node only directly behind one of these …
MAKES = re.compile(r"(?:(?:Node|Op|Named|Create|Make|Wide|Kind|GraphNodeKind)\s*\(\s*|(?:Find|Kind =|Kind:)\s*\(?\s*new\s*\(\s*|\]\s*=\s*|=>\s*new\s*\(\s*|[:?]\s*new\s*\(\s*|Add\s*\(\s*(?=$))$")
# … or in a chain of alternatives that starts with a question about the kind.
ASKS = re.compile(r"(?:Kind(?:\.Value)?|TypeName|\bkind(?:\.Value)?)\s*(?:is|==|!=)\s*(?:not)?\s*\(?[\s\w.]*$")


def tests(path):
    return ".Tests" in path


def samples(path):
    return path.endswith(("Gpu/GpuSamples.cs", "Gpu/GpuConstraintSamples.cs", "Assets/BundledSamples.cs"))


class Source:
    def __init__(self, root, path):
        self.path, self.text = path, (root / path).read_text(encoding="utf-8-sig")
        self.code, self.texts = lex(self.text)
        self.starts = [0] + [m.end() for m in re.finditer("\n", self.text)]
        self.classes = [(m.start(), m.group(1)) for m in re.finditer(r"\b(?:class|struct|record|interface)\s+(?:struct\s+|class\s+)?(\w+)", self.code)]

    def line(self, offset):
        return bisect.bisect_right(self.starts, offset)

    def owner(self, offset):
        last = ""
        for at, name in self.classes:
            if at > offset:
                break
            last = name
        return last


def measure(root):
    nodes = [json.loads(p.read_text(encoding="utf-8-sig")) for p in sorted((root / "Editor/Assets/Nodes").glob("*.json"))]
    kinds, ids = {n["kind"] for n in nodes}, {n["typeId"].lower(): n["kind"] for n in nodes}
    operators = {o["id"] for o in json.loads((root / "Converter/Gpu.Nodes/operators.json").read_text(encoding="utf-8-sig"))["operators"]}
    listed = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard", "Editor", "Converter"], cwd=root, capture_output=True, text=True, check=True).stdout.split("\n")
    gpu = gpu_operators(root)
    sources = [Source(root, p) for p in sorted(set(listed)) if p.endswith(".cs") and (root / p).is_file()]

    # Constants that hold a kind: (class, member) -> kind. Twice, because a constant may be made of another one.
    constants, spans = {}, collections.defaultdict(list)
    for _ in range(2):
        for s in sources:
            for m in re.finditer(r"\b(?:const\s+string|static\s+(?:readonly\s+)?(?:string|GraphNodeKind)|readonly\s+static\s+(?:string|GraphNodeKind))\s+(?=\w+\s*=)([^;{]*);", s.code):
                owner, real = s.owner(m.start()), s.text[m.start(1):m.end(1)]
                for d in re.finditer(r'(\w+)\s*=>?\s*(?:new(?:\s+GraphNodeKind)?\s*\(\s*)?(?:"([^"]*)"|([\w.]+))\s*\)?\s*(?=,|$)', real):
                    kind = d.group(2) if d.group(2) is not None else constants.get((owner, d.group(3))) or constants.get(tuple(d.group(3).split(".")[-2:]))
                    if kind in NOT_A_NODE.get(pathlib.PurePosixPath(s.path).name, "").split():
                        continue
                    if kind in kinds and (kind not in PORT or owner == "GraphNodeKind" or "Kind" in d.group(1)):
                        constants[(owner, d.group(1))] = kind
                        spans[s.path].append((m.start(1) + d.start(), m.start(1) + d.end()))
    members = collections.defaultdict(dict)
    for (owner, name), kind in constants.items():
        members[owner][name] = kind

    places = []
    for s in sources:
        def put(offset, kind, name):
            places.append((s.path, s.line(offset), kind, name, s.text[s.starts[s.line(offset) - 1]:].split("\n", 1)[0].strip()))

        declared = spans[s.path]
        short = pathlib.PurePosixPath(s.path).name
        for offset, value, holes in s.texts:
            name = value[9:] if value.startswith("LiberaFx.") else value
            if name in kinds:
                before = s.code[max(0, offset - 400):offset]
                if any(a <= offset < b for a, b in declared):
                    put(offset, "constant", name)
                    continue
                if name in NOT_A_NODE.get(short, "").split():
                    continue
                if name in PORT:
                    # the texts of the chain are blanks in `code`, so "a" or "b" or is '" " or " " or '
                    chain = re.sub(r'(?:"\s*"|\w+(?:\.\w+)+)\s*(?:or|and not)\s*\(?\s*', "", before[-400:])
                    if not (MAKES.search(before) or ASKS.search(chain)) or re.search(r'\]\s*=\s*$', before) and "Guid" not in s.text[s.starts[s.line(offset) - 1]:offset]:
                        continue
                put(offset, "text", name)
            elif re.fullmatch(r"[0-9a-fA-F]{8}-[0-9a-fA-F-]+", value):
                hit = ids.get(value.lower()) if len(value) == 36 else next((k for i, k in ids.items() if i.startswith(value.lower())), None)
                if hit:
                    put(offset, "id", hit if len(value) == 36 else hit + " …")
            elif re.match(r"libera\.nodes\.\w+/\w+$", value):
                put(offset, "operator", value)
            elif re.match(r"[A-Z][A-Za-z0-9]{2,}$|[A-Z]\w*\{\}\w*$", value):
                before, after = s.code[max(0, offset - 60):offset], s.code[offset + len(value) + 2:offset + len(value) + 8]
                if holes:
                    some = sorted(k for k in kinds if re.fullmatch(re.escape(value).replace(r"\{\}", r"\w+"), k))
                    good = len(value.replace("{}", "")) > 3 and re.search(r"(?:Node|Op|Named|Create|Make|new|Kind\w*|Find\w*)\s*\(\s*\$?$|(?:\?|:|=>|=)\s*$", before)
                elif re.search(r"(?:Kind|Value|TypeName|name|kind)\)?\.StartsWith\(\s*$", before) or re.match(r"\s*\+ ", after) and re.search(r"(?:new|Node|Op|Find|Kind\w*)\s*\(\s*$", before):
                    some, good = sorted(k for k in kinds if k.startswith(value)), True
                elif re.search(r"(?:Kind|Value|TypeName)\.EndsWith\(\s*$", before):
                    some, good = sorted(k for k in kinds if k.endswith(value)), True
                else:
                    continue
                if some and good and (short, value) not in {("VfxProgram.MatrixCompilation.cs", "Inverse"), ("VfxProgram.MatrixCompilation.cs", "Decompose")}:   # names of operations
                    put(offset, "pattern", value)
        for m in re.finditer(r"\b(\w+)\.(\w+)\b", s.code):
            if m.group(1) == "GpuOp" and m.group(2) in gpu:
                put(m.start(), "operator", "GpuOp." + m.group(2))
            elif m.group(2) in members.get(m.group(1), ()):
                put(m.start(), "member", members[m.group(1)][m.group(2)])
        here = {name for _, name in s.classes} | set(re.findall(r"using static [\w.]*?(\w+);", s.code))
        near = {name: kind for owner in here & members.keys() if owner != "GraphNodeKind" for name, kind in members[owner].items()}
        if near:
            for m in re.finditer(r"(?<![\w.])(%s)\b(?!\s*(?:=[^=]|\())" % "|".join(sorted(near, key=len, reverse=True)), s.code):
                put(m.start(), "member", near[m.group(1)])
    groups = {"product": [], "generated": [], "tests": [], "samples": []}
    for p in places:
        groups["tests" if tests(p[0]) else "generated" if ".generated." in p[0] else "samples" if samples(p[0]) else "product"].append(p)
    apart = collections.Counter()
    for s in sources:
        if tests(s.path) or ".generated." in s.path:
            continue
        apart["PixelStepKind"] += len(re.findall(r"\bPixelStepKind\.\w+", s.code))
        apart["VfxOpcode"] += len(re.findall(r"\bVfxOpcode\.\w+", s.code))
        apart["questions such as XSchema.IsY(…)"] += len(re.findall(r"\b\w+\.Is[A-Z]\w*\(\s*[\w.]*(?:[Kk]ind|[Nn]ode|[Dd]efinition)\b", s.code))
    lines = {s.path: len(s.starts) for s in sources}
    return groups, kinds, lines, apart


def gpu_operators(root):
    text = (root / "Converter/Gpu/GpuOperators.generated.cs").read_text(encoding="utf-8-sig")
    return set(re.findall(r"^\s*(\w+)\s*(?:=\s*\d+)?,", text[text.index("enum GpuOp"):text.index("}", text.index("enum GpuOp"))], re.M))


def state(root, product):
    """What the limit holds: the names that stand in the code, and how many places each file has. The compiler's own cards do not count,
    and neither does an operator in the file that holds its handler."""
    handlers = {path for path in {place[0] for place in product}
                if re.search(r"IGpu(Lowering|Instruction)Handler\b", (root / path).read_text(encoding="utf-8-sig"))}
    counted = [p for p in product if not OWN_CARD.match(p[3]) and not (p[2] == "operator" and p[0] in handlers)]
    return {"names": sorted({p[3] for p in counted if p[2] != "pattern"}), "files": dict(sorted(collections.Counter(p[0] for p in counted).items()))}


def compare(now, limit):
    """The faults: more places in a file, a new name, and a limit that is too high."""
    files, names = limit["files"], set(limit["names"])
    faults = [f"{path}: {count} places name a standard node, {files.get(path, 0)} are allowed" for path, count in now["files"].items() if count > files.get(path, 0)]
    faults += [f"a new name of a standard node in the code: {name}" for name in now["names"] if name not in names]
    faults += [f"{path}: {count} places are allowed, {now['files'].get(path, 0)} are there. Lower the limit with --write" for path, count in files.items() if count > now["files"].get(path, 0)]
    faults += [f"the name {name} is allowed and stands nowhere. Lower the limit with --write" for name in limit["names"] if name not in set(now["names"])]
    return faults
