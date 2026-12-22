"""Tests Tools/Convert-ProceduralGraphs.py on temporary copies, away from the repository (#114, #192, #342).

    python Tools/Test-ConvertProceduralGraphs.py [--write-table]

--write-table writes the script's table of image and geometry nodes from Editor/Assets/Nodes; the test fails when it is out of date.
"""
import json
import pathlib
import re
import shutil
import runpy
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "Tools/Convert-ProceduralGraphs.py"
OWNER, READER, RENDERER = (f"1140000{i}-0000-4000-8000-000000000001" for i in range(3))
NOISE, TINT = (f"1140000{i}-0000-4000-8000-0000000000aa" for i in range(2))

# Parameters that are younger than the old recipes. Their numbers are read by position, so these must not take a place.
LATER_PARAMETERS = {("ImageColorRamp", "keys"), ("ImageColorRamp", "between")}


def with_table(text):
    """The script's text with the tables of the image and geometry nodes as Editor/Assets/Nodes has them."""
    def table(name, prefix, operator, port, first):
        nodes = {}
        for file in (ROOT / "Editor/Assets/Nodes").glob(prefix + "*.json"):
            node = json.loads(file.read_text(encoding="utf-8"))
            if operator not in node:
                continue
            assert (node["portType"], node["portCategory"]) == (port, "Parameter"), file
            number = int(node["typeId"][-8:], 16) + first
            if prefix == "Geometry" and number > 12:
                continue  # Merge and Copy to Points: an old recipe has a shape and the modifiers 0 to 12
            if prefix == "Image" and (number > 50 or 9 <= number <= 15):
                continue  # Displace and later: no old recipe has them. The old noises stay as they were
            nodes[number] = (
                node["kind"], node["name"], tuple(item["id"] for item in node["inputPorts"]),
                tuple((item["id"], item["type"], item["name"]) for item in node["parameters"]
                      if (node["kind"], item["id"]) not in LATER_PARAMETERS))
        if prefix == "Image":
            nodes.update({number: row for number, row in runpy.run_path(str(TOOL))["NODES"].items() if 9 <= number <= 15})
        return nodes, f"{name} = {{\n" + "".join(f"    {number}: {nodes[number]!r},\n" for number in sorted(nodes)) + "}\n"

    images, image_text = table("NODES", "Image", "pixelOperator", "FloatX4", 0)
    geometry, geometry_text = table("GEOMETRY", "Geometry", "geometryOperator", "Geometry", -1)
    assert len(images) >= 50 and sorted(geometry) == list(range(-1, 13))
    return re.sub(r"(?<=# <table>\n).*?(?=# </table>\n)", lambda _: image_text + geometry_text, text, flags=re.S)


def run(*arguments):
    """Runs a copy of the script that has no repository around it, as people download it."""
    with tempfile.TemporaryDirectory(prefix="convert-") as folder:
        tool = shutil.copy(TOOL, folder)
        return subprocess.run([sys.executable, tool, *map(str, arguments)], capture_output=True, text=True, encoding="utf-8")


def parameter(name, kind, value):
    return {"Id": name, "Type": kind, "Value": value}


def edge(source, target, port):
    return {"SourceNodeId": source, "TargetNodeId": target, "TargetPortId": port, "SourcePortId": "value"}


def state():
    """A document with one edited material, a wire to one of its stage pins and a renderer link to its particle parameter."""
    recipe = {"operations": [
        {"id": NOISE, "kind": 13, "inputA": 0, "inputB": 0, "seed": 3000000000, "values": [4, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]},
        {"id": TINT, "kind": 38, "inputA": 0, "inputB": 0, "seed": 1, "values": [1] * 12, "parameterName": "Tint", "parameterWidth": 3},
        {"id": NOISE[:-2] + "bb", "kind": 29, "inputA": 1, "inputB": 2, "seed": 1, "values": [0] * 12}], "outputRegister": 3, "blend": "additive"}
    link = json.dumps([{"parameterId": TINT, "attribute": "Color", "slot": 0, "components": 3}])
    return {"Nodes": [
        {"Id": OWNER, "Kind": "ProceduralMaterial", "Name": "\u7d75", "Curve": None, "ChildGraph": None, "Parameters": [
            {"Id": "proceduralState", "Type": "string", "Value": json.dumps(recipe)},
            {"Id": f"stage_{NOISE.replace('-', '')}_0", "Type": "vector4", "Value": [7, 5, 0, 0]}]},
        {"Id": READER, "Kind": "Float", "Name": "proceduralState", "Parameters": []},
        {"Id": RENDERER, "Kind": "SpriteRenderer", "Name": "R", "Parameters": [
            {"Id": "particleMaterialBindings", "Type": "string", "Value": link}]}],
        "Connections": [{"SourceNodeId": READER, "TargetNodeId": OWNER, "TargetPortId": f"stage_{NOISE.replace('-', '')}_p0"}]}


def project(archives=()):
    document = state()
    entry = {"Id": "e2", "ParentId": "e1", "PreferredChildId": None, "State": state(), "ArchiveIndex": 0}
    old = {"Id": "e1", "ParentId": None, "PreferredChildId": "e2", "ArchiveId": "a", "ArchiveIndex": 0}
    document["History"] = {"RootId": "e1", "CurrentNodeId": "e2", "Entries": [old, entry] if archives else [entry], "Archives": list(archives)}
    return document


class Convert(unittest.TestCase):
    def setUp(self):
        self.folder = pathlib.Path(tempfile.mkdtemp(prefix="image-graphs-"))
        self.addCleanup(shutil.rmtree, self.folder)

    def write(self, name, document, bom=b"", newline="\r\n"):
        path = self.folder / name
        path.write_bytes(bom + json.dumps(document, indent=2, ensure_ascii=False).replace("\n", newline).encode("utf-8"))
        return path

    def check(self, document):
        owner, _, renderer = document["Nodes"]
        noise, tint, multiply, result = owner["ChildGraph"]["Nodes"]
        self.assertEqual([noise["Kind"], tint["Kind"], result["Kind"]], ["ImageNoise", "ImageParticleParam", "ImageResult"])
        values = {item["Id"]: item["Value"] for item in noise["Parameters"]}
        self.assertEqual(values["seed"], 3000000000 - (1 << 32))
        self.assertEqual((values["noise"], values["scaleU"], values["scaleV"]), ("fbm", 4, 3))     # 9 / 16 of 7, the value saved beside the stage list, and of 5
        self.assertEqual(document["Connections"][0]["TargetPortId"], f"stage_{noise['Id'].replace('-', '')}_p0")
        self.assertEqual(values["exposed"], "scaleU")     # the value with the wire, and no other
        link = next(item["Value"] for item in tint["Parameters"] if item["Id"] == "link")
        self.assertEqual(json.loads(renderer["Parameters"][0]["Value"])[0]["parameterId"], link)
        self.assertEqual({item["Id"]: item["Value"] for item in owner["Parameters"]},
                         {"resolution": 256, "blend": "additive", "emission": 1, "doubleSided": True})

    def test_document_and_history(self):
        path = self.write("a.lfxproj", project(), b"\xef\xbb\xbf")
        before = path.read_bytes()
        self.assertEqual(run("--dry-run", self.folder).returncode, 0)
        self.assertEqual(path.read_bytes(), before)
        result = run(self.folder)
        self.assertEqual(result.returncode, 0, result.stderr)
        data = path.read_bytes()
        self.assertTrue(data.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(data.count(b"\n"), data.count(b"\r\n"))
        document = json.loads(data.decode("utf-8-sig"))
        self.check(document)
        self.check(document["History"]["Entries"][0]["State"])
        self.assertIn("0 of 1 files changed", run(self.folder).stdout)
        self.assertEqual(path.read_bytes(), data)

    def test_unedited_texture_with_a_wire(self):
        document = {"Nodes": [{"Id": OWNER, "Kind": "ProceduralTexture", "Name": "T", "Parameters": []}], "Connections": [
            {"SourceNodeId": READER, "TargetNodeId": OWNER, "TargetPortId": "stage_89e9b18d9ea248c0bb26a89000000011_p2"}]}
        path = self.write("a.lfxproj", document)
        self.assertIn("1 of 1 files changed", run(path).stdout)
        changed = json.loads(path.read_text(encoding="utf-8"))
        radial = changed["Nodes"][0]["ChildGraph"]["Nodes"][0]
        self.assertEqual(radial["Parameters"][-1], {"Id": "exposed", "Type": "string", "Value": "scale"})
        self.assertEqual(changed["Connections"][0]["TargetPortId"], f"stage_{radial['Id'].replace('-', '')}_p2")

    def test_model(self):
        twist, taper = NOISE, TINT
        def modifier(identity, kind, **more):
            return {"id": identity, "kind": kind, "axis": 1, "count": 1, "seed": 1, "flags": 1, "values": [0] * 16, **more}
        recipe = {"shape": 1, "segmentsU": 4, "size": [2, 1, 1], "pivotMode": 5, "modifiers": [
            modifier(twist, 0, name="Turn", values=[80] + [0] * 11 + [1, 2, 3, 0], flags=3), modifier(taper, 5, axis=2, count=3, seed=3000000000)]}
        document = {"Nodes": [{"Id": OWNER, "Kind": "ProceduralModel", "Name": "M", "ChildGraph": None, "Parameters": [
            {"Id": "proceduralState", "Type": "proceduralState", "Value": json.dumps(recipe)},
            {"Id": f"stage_{taper.replace('-', '')}_0", "Type": "vector4", "Value": [.5, 2, 0, 1]}]}], "Connections": [
            {"SourceNodeId": READER, "TargetNodeId": OWNER, "TargetPortId": f"stage_{twist.replace('-', '')}_p13"}]}
        path = self.write("a.lfxproj", document)
        result = run(path)
        self.assertIn("1 of 1 files changed", result.stdout, result.stderr)
        changed = json.loads(path.read_text(encoding="utf-8"))
        owner = changed["Nodes"][0]
        self.assertEqual(owner["Parameters"], [])
        nodes, wires = owner["ChildGraph"]["Nodes"], owner["ChildGraph"]["Connections"]
        self.assertEqual([node["Kind"] for node in nodes], ["GeometryShape", "GeometryTwist", "GeometryNoise", "GeometryResult"])
        self.assertEqual([(edge["SourceNodeId"], edge["TargetNodeId"]) for edge in wires], [(a["Id"], b["Id"]) for a, b in zip(nodes, nodes[1:])])
        shape, turn, noise = ({item["Id"]: item["Value"] for item in node["Parameters"]} for node in nodes[:3])
        self.assertEqual((shape["shape"], shape["segmentsU"], shape["segmentsV"], shape["size"], shape["pivotMode"]), ("Slash", 4, 8, [2, 1, 1], "Start"))
        self.assertEqual((nodes[1]["Name"], turn["angle"], turn["customPivot"], turn["centerZ"], turn["exposed"]), ("Turn", 80, True, 3, "centerY"))
        self.assertEqual((noise["axis"], noise["count"], noise["seed"], noise["amplitude"], noise["speed"]), ("Z", 3, 3000000000 - (1 << 32), .5, 1))
        self.assertEqual(changed["Connections"][0]["TargetPortId"], f"stage_{nodes[1]['Id'].replace('-', '')}_p13")
        self.assertIn("0 of 1 files changed", run(path).stdout)
        recipe["animatedBase"] = True
        document["Nodes"][0]["Parameters"][0]["Value"] = json.dumps(recipe)
        self.assertEqual(run(self.write("b.lfxproj", document)).returncode, 1)

    def test_gpu_custom_slots(self):
        """#225: numbers become names in GPU renderers (a saved attribute key is kept), and CPU renderers keep them."""
        def custom(*slot):
            return {"Id": READER, "Kind": "RenderParticleCustom", "Name": "Custom", "Parameters": [{"Id": "slot", "Type": "int", "Value": slot[0]}]} if slot else \
                   {"Id": READER, "Name": "Custom", "Kind": "RenderParticleCustom"}
        def document(renderer, components, first=custom(), program=("gpuState", {"program": {"attributes": [
                {"id": "Custom0", "type": "Float"}, {"id": "Custom1", "key": NOISE, "type": "Float"}]}})):
            links = [{"parameterId": TINT, "attribute": "Custom", "slot": 0, "components": item} for item in components]
            group = {"Id": TINT, "Kind": "GraphGroup", "Name": "G", "ChildGraph": {"Nodes": [custom(2)], "Connections": []}}
            card = {"Id": RENDERER, "Kind": renderer, "Name": "R", "Parameters": [{"Id": "particleMaterialBindings", "Type": "string", "Value": json.dumps(links)}],
                    "ChildGraph": {"Nodes": [first, group], "Connections": []}}
            return {"Nodes": [{"Id": OWNER, "Kind": "GpuParticle", "Name": "P", "Parameters": [{"Id": program[0], "Type": "gpuState", "Value": program[1]}],
                               "ChildGraph": {"Nodes": [card], "Connections": []}}], "Connections": []}
        path = self.write("a.lfxproj", document("GpuParticleSpriteRenderer", ["X", "YYY"]))
        self.assertEqual(run(path).returncode, 0)
        card = json.loads(path.read_text(encoding="utf-8"))["Nodes"][0]["ChildGraph"]["Nodes"][0]
        links = json.loads(card["Parameters"][0]["Value"])
        # The first key is ParticleAbi.AttributeKey of an attribute without a key (RenderParticleCustomTests has the same number).
        self.assertEqual([(link["attribute"], link["slot"], link["components"]) for link in links],
                         [("GpuCustom:15dbd6463a43efe33b8e449f7ac2fa63", 0, "X"), (f"GpuCustom:{NOISE.replace('-', '')}", 1, "XXX")])
        first, group = card["ChildGraph"]["Nodes"]
        for node, name in ((first, "Custom0"), (group["ChildGraph"]["Nodes"][0], "Custom2")):
            self.assertEqual({item["Id"]: item["Value"] for item in node["Parameters"]}, {"attribute": name, "type": "Float"})
        self.assertIn("0 of 1 files changed", run(path).stdout)
        self.assertIn("0 of 1 files changed", run(self.write("a.lfxproj", document("CpuParticleSpriteDraw", ["XZ"]))).stdout)
        for bad in (document("GpuParticleSpriteRenderer", ["XZ"]), document("GpuParticleModelRenderer", [], custom(3))):
            self.assertEqual(run(self.write("a.lfxproj", bad)).returncode, 1)

    def test_compressed_history(self):
        path = self.write("a.lfxproj", project([{"Id": "a", "Count": 1, "Data": "AAAA"}]), newline="\n")
        before = path.read_bytes()
        refused = run(path)
        self.assertEqual((refused.returncode, path.read_bytes()), (1, before))
        self.assertIn("--drop-history", refused.stderr)
        result = run("--drop-history", path)
        self.assertEqual(result.returncode, 0, result.stderr)
        document = json.loads(path.read_text(encoding="utf-8"))
        self.check(document)
        history = document["History"]
        self.check(history["Entries"][0]["State"])
        self.assertEqual((history["RootId"], len(history["Entries"]), history["Entries"][0]["ParentId"], history["Archives"]), ("e2", 1, None, []))

    def test_one_refusal_writes_nothing(self):
        good = self.write("a.lfxproj", project())
        before = good.read_bytes()
        bad = project()
        bad["Nodes"][0]["Parameters"][0]["Value"] = "{}"
        self.write("b.lfxproj", bad)
        result = run(self.folder)
        self.assertEqual((result.returncode, good.read_bytes()), (1, before))
        self.assertIn("b.lfxproj", result.stderr)

    def blending(self, cards, materials, wires, kind="CpuParticle", state=None):
        """Converts one particle node with `cards` {name: (kind, parameters)}; `wires` {card name: material name}."""
        ids = {name: f"342000{index:02d}-0000-4000-8000-000000000001" for index, name in enumerate(["P", *cards, *materials])}
        pins = {name: ids[name][:-2] + "ff" for name in cards}
        child = {"Nodes": [{"Id": ids[name], "Kind": card, "Name": name, "Parameters": [parameter(*item) for item in values]}
                           for name, (card, values) in cards.items()] +
                          [{"Id": pin, "Kind": "CpuParticleInputMaterial", "Name": "M", "Parameters": None} for pin in pins.values()],
                 "Connections": [edge(pins[name], ids[name], "material") for name in cards]}
        document = {"Nodes": [{"Id": ids["P"], "Kind": kind, "Name": "P", "ChildGraph": child, "Parameters": state or []},
                              {"Id": OWNER, "Kind": "Reroute", "Name": "Reroute", "Parameters": []}] +
                             [{"Id": ids[name], "Kind": material, "Name": name, "X": 0, "Y": 0, "ChildGraph": None, "Parameters": values}
                              for name, (material, values) in materials.items()],
                    "Connections": [edge(OWNER if via else ids[material], ids["P"], "cpu:" + pins[card])
                                    for card, (material, via) in wires.items()] +
                                   [edge(ids[material], OWNER, "in") for material, via in wires.values() if via]}
        path = self.write("blend.lfxproj", document)
        result = run(path)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 of 1 files changed", run(path).stdout)
        changed = json.loads(path.read_text(encoding="utf-8"))
        nodes = {node["Id"]: node for node in changed["Nodes"]}
        blends = {}
        for card, pin in pins.items():
            source = next((item["SourceNodeId"] for item in changed["Connections"] if item["TargetPortId"] == "cpu:" + pin), None)
            if source == OWNER:
                source = next(item["SourceNodeId"] for item in changed["Connections"] if item["TargetNodeId"] == OWNER)
            blends[card] = None if source is None else (nodes[source]["Name"], next(
                (item["Value"] for item in nodes[source]["Parameters"] if item["Id"] == "blend"), "alpha"))
        inner = next(node for node in changed["Nodes"] if node["Id"] == ids["P"])["ChildGraph"]["Nodes"]
        self.assertFalse([item for node in inner for item in node["Parameters"] or [] if item["Id"] in ("blendMode", "additive")])
        return blends, changed

    def test_cards_give_their_blending_to_the_material(self):
        sprite = lambda blend: ("CpuParticleSpriteDraw", [("drawScale", "float", 1), ("blendMode", "string", blend)])
        own, shared, glow = (("ProceduralMaterial", []), ("ProceduralMaterial", [parameter("blend", "string", "alpha")]),
                             ("ProceduralMaterial", [parameter("blend", "string", "additive")]))
        blends, _ = self.blending(
            {"Own": sprite("Additive"), "SharedA": sprite("Additive"), "SharedB": sprite("Alpha"), "Glow": sprite("Alpha"),
             "Engine": sprite("Additive"), "Ribbon": ("GpuParticleRibbonRenderer", [("additive", "bool", True)]), "Bare": sprite("Alpha")},
            {"O": own, "S": shared, "G": glow, "E": ("EngineMaterial", []), "R": own},
            {"Own": ("O", False), "SharedA": ("S", False), "SharedB": ("S", False), "Glow": ("G", False), "Engine": ("E", False),
             "Ribbon": ("R", False)})
        self.assertEqual(blends, {"Own": ("O", "additive"), "SharedA": ("S (additive)", "additive"), "SharedB": ("S", "alpha"),
                                  "Glow": ("G", "additive"), "Engine": ("E", "alpha"), "Ribbon": ("R", "additive"), "Bare": None})

    def test_reroute_to_the_material(self):
        blends, _ = self.blending({"A": ("CpuParticleSpriteDraw", [("blendMode", "string", "Additive")])},
                                  {"O": ("ProceduralMaterial", [])}, {"A": ("O", True)})
        self.assertEqual(blends["A"][1], "additive")

    def test_glow_without_a_material(self):
        plain, soft = [("blendMode", "string", "Additive")], [("softDistance", "float", .5), ("cameraFadeStart", "float", 1), ("cameraFadeLength", "float", 2)]
        blends, changed = self.blending({"A": ("CpuParticleSpriteDraw", plain), "B": ("CpuParticleSpriteDraw", plain),
                                         "C": ("CpuParticleSpriteDraw", soft + plain)}, {}, {})
        self.assertEqual(set(blends.values()), {("Plain additive material", "additive")})
        materials = [node for node in changed["Nodes"] if node["Kind"] == "ProceduralMaterial"]
        self.assertEqual([[node["Kind"] for node in material["ChildGraph"]["Nodes"]] for material in materials],
                         [["ImageConstant", "ImageResult"],
                          ["ImageConstant", "ImageDepthFade", "ImageAlphaMask", "ImageCameraFade", "ImageAlphaMask", "ImageResult"]])
        fades = [item for node in materials[1]["ChildGraph"]["Nodes"] for item in node["Parameters"] if item["Id"].startswith("fade")]
        self.assertEqual([item["Value"] for item in fades], [.5, 1, 2])
        card = next(node for node in changed["Nodes"][0]["ChildGraph"]["Nodes"] if node["Name"] == "C")
        self.assertEqual({item["Value"] for item in card["Parameters"]}, {0})

    def test_gpu_sprites(self):
        state = {"program": {"flow": [{"id": "renderStep", "kind": "renderSprite"}, {"id": "other", "kind": "renderSprite"}]},
                 "rendererSettings": {"renderStep": {"material": "builtin:default-sprite-additive"}, "other": {"material": "builtin:default-sprite-additive"}}}
        for value in (state, json.dumps(state)):
            blends, changed = self.blending({"A": ("GpuParticleSpriteRenderer", [("flowId", "string", "renderStep")])}, {}, {},
                                            "GpuParticle", [parameter("gpuState", "gpuState", value)])
            self.assertEqual(blends, {"A": ("Plain additive material", "additive")})
            self.assertNotIn("sprite-additive", json.dumps(changed))
            # "other" has no card yet: the editor makes it, with this id for its material input (GpuRenderGraph.Id).
            # The file holds that input too: a project with a wire to a pin that is not there does not open.
            wired = {item["TargetPortId"][4:] for item in changed["Connections"] if item["TargetPortId"].startswith("cpu:")}
            self.assertEqual(len(wired), 2)
            self.assertEqual(wired, {node["Id"] for node in changed["Nodes"][0]["ChildGraph"]["Nodes"]
                                     if node["Kind"] == "CpuParticleInputMaterial"})

    @staticmethod
    def picture(kind, values, *rest, wires=()):
        """A texture of 1140000a: an old noise with these values, further nodes (kind, parameters), and wires (from, to, input)."""
        ids = [f"{number:08x}-0000-4000-8000-000000000357" for number in range(len(rest) + 1)]
        nodes = [{"Id": identity, "Kind": name, "Name": "Image Fractal" if index == 0 else "N", "X": index * 330, "Y": 0,
                  "Parameters": [parameter(key, "int" if isinstance(value, int) else "float", value) for key, value in saved.items()]}
                 for index, (identity, (name, saved)) in enumerate(zip(ids, [(kind, values), *rest]))]
        return {"Nodes": [{"Id": OWNER, "Kind": "ProceduralTexture", "Name": "T", "Parameters": [],
                           "ChildGraph": {"Nodes": nodes, "Connections": [edge(ids[a], ids[b], port) for a, b, port in wires]}}], "Connections": []}

    def converted(self, document):
        path = self.write("n.lfxproj", document)
        result = run(path)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 of 1 files changed", run(path).stdout)
        child = json.loads(path.read_text(encoding="utf-8"))["Nodes"][0]["ChildGraph"]
        return ([(node["Kind"], {item["Id"]: item["Value"] for item in node["Parameters"]}) for node in child["Nodes"]],
                [([node["Id"] for node in child["Nodes"]].index(wire["SourceNodeId"]), [node["Id"] for node in child["Nodes"]].index(wire["TargetNodeId"]),
                  wire["TargetPortId"]) for wire in child["Connections"]], result.stdout)

    def test_noises(self):
        # A ramp reads one number: only its positions change. The turns keep the speed.
        nodes, wires, _ = self.converted(self.picture("89e9b18d-9ea2-48c0-bb26-a8910000000d", {"frequencyU": 8, "frequencyV": 5, "speedU": 0, "speedV": -1.25, "octaves": 4, "roughness": .5},
                                                      ("ImageColorRamp", {"lower": .5, "upper": .8}), ("ImageResult", {}), wires=[(0, 1, "a"), (1, 2, "color")]))
        self.assertEqual(nodes[0], ("ImageNoise", {"noise": "fbm", "scaleU": 5, "stretch": True, "scaleV": 3, "octaves": 4, "gain": .5,
                                                   "seed": 1, "turnsU": 0, "turnsV": -1, "seconds": 4}))
        self.assertEqual((len(nodes), nodes[1][1]["lower"]), (3, .5))
        self.assertTrue(.93 < nodes[1][1]["upper"] < .95)
        self.assertEqual(wires, [(0, 1, "a"), (1, 2, "color")])
        # Noise has its number in alpha too, as the old ones had: the wires stay.
        cells = {"frequencyU": 4.6, "frequencyV": 5, "speedU": .5, "speedV": .5, "seed": 7}
        nodes, wires, _ = self.converted(self.picture("ImageCellular", cells, ("ImageMultiply", {}), ("ImageAlphaMask", {}), ("ImageResult", {}),
                                                      wires=[(0, 1, "a"), (1, 2, "color"), (0, 2, "mask"), (2, 3, "color")]))
        self.assertEqual([kind for kind, _ in nodes], ["ImageNoise", "ImageMultiply", "ImageAlphaMask", "ImageResult"])
        self.assertEqual(nodes[0][1] | {"seconds": 0}, {"noise": "worleyF1", "scaleU": 5, "stretch": False, "scaleV": 5, "seed": 7, "turnsU": 1, "turnsV": 1, "seconds": 0} |
                         {"turnsU": nodes[0][1]["turnsU"], "turnsV": nodes[0][1]["turnsV"]})
        self.assertLess(abs(nodes[0][1]["turnsU"] / nodes[0][1]["seconds"] - .5 / 4.6), .006)
        self.assertEqual(wires, [(0, 1, "a"), (1, 2, "color"), (0, 2, "mask"), (2, 3, "color")])
        # Curl: a note says what is left to do.
        nodes, _, told = self.converted(self.picture("ImageCurl", {}, ("ImageWarpUV", {"amplitude": .1, "center": 0}), wires=[(0, 1, "offset")]))
        self.assertEqual((nodes[0][0], nodes[0][1]["scaleU"], nodes[0][1]["octaves"], len(nodes)), ("ImageCurlNoise", 8, 1, 2))
        self.assertIn("Curl Noise", told)
        # A wire that sets a speed cannot become whole turns.
        document = self.picture("ImageFractal", {})
        document["Connections"] = [edge(READER, OWNER, "stage_00000000000040008000000000000357_p2")]
        path = self.write("n.lfxproj", document)
        before = path.read_bytes()
        result = run(path)
        self.assertEqual((result.returncode, path.read_bytes()), (1, before))
        self.assertIn("speed", result.stderr)

    def test_places(self):
        """The same stages and places as CardGraphTests.Layout, so the editor and the script lay a graph out alike."""
        namespace = runpy.run_path(str(TOOL))
        reads = [[], [0], [1], [], [2, 3], [4], [5, 0], [], [6]]
        nodes = [{"Id": number} for number in range(len(reads))]
        edges = [{"SourceNodeId": source, "TargetNodeId": target} for target, sources in enumerate(reads) for source in sources]
        places = [((x - 80) // 300, (y - 80) // 280) for x, y in namespace["places"](nodes, edges)]
        self.assertEqual(places, [(0, 0), (1, 2), (2, 2), (0, 1), (3, 1), (4, 1), (5, 0), (0, 2), (6, 0)])

    def test_table_is_current(self):
        text = TOOL.read_text(encoding="utf-8")
        self.assertTrue(text == with_table(text), "run python Tools/Test-ConvertProceduralGraphs.py --write-table")

    def test_samples_are_converted(self):
        result = run("--dry-run", ROOT / "Editor/Assets")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 of ", result.stdout)


if __name__ == "__main__":
    if sys.argv[1:] == ["--write-table"]:
        TOOL.write_text(with_table(TOOL.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
    else:
        unittest.main()
