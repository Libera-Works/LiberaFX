"""Tests Tools/Convert-ProceduralGraphs.py on temporary copies, away from the repository (#114, #192).

    python Tools/Test-ConvertProceduralGraphs.py [--write-table]

--write-table writes the script's table of image and geometry nodes from Assets/Nodes; the test fails when it is out of date.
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


def with_table(text):
    """The script's text with the tables of the image and geometry nodes as Assets/Nodes has them."""
    def table(name, prefix, operator, port, first):
        nodes = {}
        for file in (ROOT / "Assets/Nodes").glob(prefix + "*.json"):
            node = json.loads(file.read_text(encoding="utf-8"))
            if operator not in node:
                continue
            assert (node["portType"], node["portCategory"]) == (port, "Parameter"), file
            number = int(node["typeId"][-8:], 16) + first
            if prefix == "Geometry" and number > 12:
                continue  # Merge and Copy to Points: an old recipe has a shape and the modifiers 0 to 12
            nodes[number] = (
                node["kind"], node["name"], tuple(item["id"] for item in node["inputPorts"]),
                tuple((item["id"], item["type"], item["name"]) for item in node["parameters"]))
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
        self.assertEqual([tint["Kind"], result["Kind"]], ["ImageParticleParam", "ImageResult"])
        values = {item["Id"]: item["Value"] for item in noise["Parameters"]}
        self.assertEqual(values["seed"], 3000000000 - (1 << 32))
        self.assertIn(7, values.values())     # the value saved beside the stage list wins
        self.assertEqual(document["Connections"][0]["TargetPortId"], f"stage_{noise['Id'].replace('-', '')}_p0")
        self.assertEqual(values["exposed"], "frequencyU")     # the value with the wire, and no other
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
        result = run("--dry-run", ROOT / "Assets")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 of ", result.stdout)


if __name__ == "__main__":
    if sys.argv[1:] == ["--write-table"]:
        TOOL.write_text(with_table(TOOL.read_text(encoding="utf-8")), encoding="utf-8", newline="\n")
    else:
        unittest.main()
