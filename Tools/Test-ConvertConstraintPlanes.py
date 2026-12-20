"""Tests Tools/Convert-ConstraintPlanes.py on temporary copies (#193)."""
import copy
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "Tools/Convert-ConstraintPlanes.py"
PLANE = [{"Id": "collidePlane", "Type": "bool", "Value": True}, {"Id": "planeNormal", "Type": "vector3", "Value": [0, 2, 0]},
         {"Id": "planeOffset", "Type": "float", "Value": -0.5}]
OLD = {"collidePlane", "planeNormal", "planeOffset"}


def run(*arguments):
    return subprocess.run([sys.executable, str(TOOL), *map(str, arguments)], capture_output=True, text=True, encoding="utf-8")


def walk(value):
    """Every object in a document."""
    if isinstance(value, dict):
        yield value
        value = list(value.values())
    if isinstance(value, list):
        for item in value:
            yield from walk(item)


def sample(name, kind, fields=PLANE):
    """A saved sample with the fields on its Constraint card."""
    document = json.loads((ROOT / f"Assets/Samples/{name}.lfxproj").read_text(encoding="utf-8-sig"))
    for item in walk(document):
        if item.get("Kind") == kind:
            item["Parameters"] = item["Parameters"] + copy.deepcopy(fields)
    return document


def values(node):
    return {item["Id"]: item["Value"] for item in node["Parameters"]}


class Convert(unittest.TestCase):
    def setUp(self):
        self.folder = pathlib.Path(tempfile.mkdtemp(prefix="constraint-planes-"))
        self.addCleanup(shutil.rmtree, self.folder)

    def write(self, name, document, bom=b"", newline="\r\n", indent=2):
        path = self.folder / name
        path.write_bytes(bom + json.dumps(document, indent=indent, ensure_ascii=False).replace("\n", newline).encode("utf-8"))
        return path

    def convert(self, path):
        result = run(path)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("1 of 1 files changed", result.stdout)
        done = path.read_bytes()
        self.assertIn("0 of 1 files changed", run(path).stdout)
        self.assertEqual(path.read_bytes(), done)
        return json.loads(done.decode("utf-8-sig"))

    def chain(self, document, card_kind, shape_kind):
        """Every graph with the card: (graph, card, its one shape)."""
        found = []
        for graph in walk(document):
            nodes = graph.get("Nodes")
            if not isinstance(nodes, list) or not any(node.get("Kind") == card_kind for node in nodes):
                continue
            card, = (node for node in nodes if node["Kind"] == card_kind)
            shape, = (node for node in nodes if node["Kind"] == shape_kind)
            self.assertFalse(OLD & values(card).keys())
            self.assertEqual(values(shape), {"shape": "plane", "normal": [0, 2, 0], "offset": -0.5})
            found.append((graph["Connections"], card["Id"], shape["Id"]))
        self.assertTrue(found)
        return found

    def test_solver_of_cpu_particles(self):
        path = self.write("a.lfxproj", sample("CpuConstraintRope", "CpuParticleConstraintSolver"), b"\xef\xbb\xbf")
        before = path.read_bytes()
        self.assertEqual(run("--dry-run", self.folder).returncode, 0)
        self.assertEqual(path.read_bytes(), before)
        document = self.convert(path)
        data = path.read_bytes()
        self.assertTrue(data.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(data.count(b"\n"), data.count(b"\r\n"))
        for edges, card, shape in self.chain(document, "CpuParticleConstraintSolver", "CpuParticleConstraintShape"):
            into, = (edge for edge in edges if edge["TargetNodeId"] == card)
            self.assertEqual((into["SourceNodeId"], into["SourcePortId"], into["TargetPortId"]), (shape, "then", "signal"))
            first, = (edge for edge in edges if edge["TargetNodeId"] == shape)
            self.assertEqual((first["SourcePortId"], first["TargetPortId"]), ("then", "signal"))

    def test_constrain_points(self):
        for indent in (2, None):
            path = self.write("a.lfxproj", sample("DirectRubberBand", "PointSetConstrain"), indent=indent)
            for edges, card, shape in self.chain(self.convert(path), "PointSetConstrain", "PointSetConstraintShape"):
                out, = (edge for edge in edges if edge["SourceNodeId"] == card)
                self.assertEqual((out["TargetNodeId"], out["TargetPortId"], out["SourcePortId"]), (shape, "value", "points"))
                self.assertTrue(any(edge["SourceNodeId"] == shape and edge["SourcePortId"] == "points" for edge in edges))

    def test_a_plane_that_was_off_only_leaves(self):
        document = sample("DirectRubberBand", "PointSetConstrain", [{**PLANE[0], "Value": False}, *PLANE[1:]])
        path = self.write("a.lfxproj", document)
        self.assertEqual(self.convert(path), sample("DirectRubberBand", "PointSetConstrain", []))

    def test_gpu_section(self):
        section = {"stretchTopology": "Links", "iterations": 8, "collidePlane": True, "planeNormal": [0, 1, 0], "planeOffset": -0.25}
        node = {"Id": "n", "Kind": "GpuParticle", "Parameters": [{"Id": "program", "Type": "gpu", "Value": {"kernels": [], "constraints": section}}]}
        path = self.write("a.lfxgroup", {"Nodes": [node], "Connections": []})
        value = self.convert(path)["Nodes"][0]["Parameters"][0]["Value"]
        self.assertEqual(value, {"kernels": [], "constraints": {"stretchTopology": "Links", "iterations": 8,
                                                                "shapes": [{"shape": "plane", "normal": [0, 1, 0], "offset": -0.25}]}})

    def test_compressed_history(self):
        state = sample("DirectRubberBand", "PointSetConstrain")
        entries = [{"Id": "e1", "ParentId": None, "PreferredChildId": "e2", "ArchiveId": "a"},
                   {"Id": "e2", "ParentId": "e1", "PreferredChildId": None, "State": {key: state[key] for key in ("Nodes", "Connections")}}]
        document = {**state, "History": {"RootId": "e1", "CurrentNodeId": "e2", "Entries": entries, "Archives": [{"Id": "a", "Data": "x"}]}}
        path = self.write("a.lfxproj", document)
        before = path.read_bytes()
        result = run(path)
        self.assertEqual((result.returncode, path.read_bytes()), (1, before))
        self.assertIn("--drop-history", result.stderr)
        self.assertEqual(run("--drop-history", path).returncode, 0)
        changed = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual([entry["Id"] for entry in changed["History"]["Entries"]], ["e2"])
        self.assertEqual(len(self.chain(changed, "PointSetConstrain", "PointSetConstraintShape")), 2)
        # Without the fields such a file needs nothing.
        path = self.write("a.lfxproj", {**sample("DirectRubberBand", "PointSetConstrain", []), "History": document["History"] | {"Entries": entries[:1]}})
        self.assertIn("0 of 1 files changed", run(path).stdout)

    def test_one_refusal_writes_nothing(self):
        good = self.write("a.lfxproj", sample("DirectRubberBand", "PointSetConstrain"))
        before = good.read_bytes()
        (self.folder / "b.lfxproj").write_text("{ not json", encoding="utf-8")
        result = run(self.folder)
        self.assertEqual((result.returncode, good.read_bytes()), (1, before))
        self.assertIn("b.lfxproj", result.stderr)

    def test_samples_need_nothing(self):
        result = run("--dry-run", ROOT / "Assets/Samples")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 of ", result.stdout)


if __name__ == "__main__":
    unittest.main()
