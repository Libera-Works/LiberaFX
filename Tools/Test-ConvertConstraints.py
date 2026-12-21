"""Tests Tools/Convert-Constraints.py on temporary copies (#193)."""
import copy
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "Tools/Convert-Constraints.py"
PLANE = [{"Id": "collidePlane", "Type": "bool", "Value": True}, {"Id": "planeNormal", "Type": "vector3", "Value": [0, 2, 0]},
         {"Id": "planeOffset", "Type": "float", "Value": -0.5}]
SOLVER, SHAPE = "CpuParticleConstraintSolver", "CpuParticleConstraintShape"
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
    document = json.loads((ROOT / f"Editor/Assets/Samples/{name}.lfxproj").read_text(encoding="utf-8-sig"))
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
        path = self.write("a.lfxproj", sample("CpuConstraintRope", SOLVER), b"\xef\xbb\xbf")
        before = path.read_bytes()
        self.assertEqual(run("--dry-run", self.folder).returncode, 0)
        self.assertEqual(path.read_bytes(), before)
        document = self.convert(path)
        data = path.read_bytes()
        self.assertTrue(data.startswith(b"\xef\xbb\xbf"))
        self.assertEqual(data.count(b"\n"), data.count(b"\r\n"))
        for edges, card, shape in self.chain(document, SOLVER, SHAPE):
            self.assertEqual(edges, [{"SourceNodeId": shape, "TargetNodeId": card, "TargetPortId": "shapes", "SourcePortId": None}])

    def old(self, shapes=0, behind=False):
        """The rope as it was saved before the Constraint graph: its cards in the Signal chain of Update. `behind`: the
        last card hands the Signal on to one more node."""
        document = sample("CpuConstraintRope", SOLVER, [])
        for graph in walk(document):
            layer = next((node for node in graph.get("Nodes") or [] if node.get("Kind") == "ParticleConstraintLayer"), None)
            if layer is None:
                continue
            graph["Nodes"].remove(layer)
            update, = (node["ChildGraph"] for node in graph["Nodes"] if node["Kind"] == "CpuParticleUpdate")
            solver = {**layer["ChildGraph"]["Nodes"][-1], "PortType": "Signal", "PortCategory": "Signal"}
            cards = [{**solver, "Id": f"00000000-0000-4000-8000-00000000000{number}", "Kind": SHAPE, "Name": f"Shape {number}",
                      "Parameters": [{"Id": "offset", "Type": "float", "Value": number}]} for number in range(shapes)] + [solver]
            if behind:
                cards.append({**solver, "Id": "00000000-0000-4000-8000-00000000000a", "Kind": "CpuParticleSetAge", "Name": "Behind"})
            at = next(node["Id"] for node in update["Nodes"] if node["Kind"] == "CpuParticleAttributesOutput")
            for card in cards:
                update["Nodes"].append(card)
                update["Connections"].append({"SourceNodeId": at, "TargetNodeId": card["Id"], "TargetPortId": "signal", "SourcePortId": "then"})
                at = card["Id"]
        return document

    def test_cards_of_update_move_into_the_constraint_graph(self):
        # The bundled rope, back in its old form, becomes the bundled rope but for the container's own id and the places of the cards.
        def plain(document):
            for graph in walk(document):
                for node in graph.get("Nodes") or []:
                    node.pop("X", None), node.pop("Y", None)
                    if node.get("Kind") == "ParticleConstraintLayer":
                        node["Id"] = "layer"
                if graph.get("Nodes"):
                    graph["Nodes"].sort(key=lambda node: node["Id"])
            return document
        path = self.write("a.lfxproj", self.old())
        self.assertEqual(plain(self.convert(path)), plain(sample("CpuConstraintRope", SOLVER, [])))
        for indent in (2, None):
            document = self.convert(self.write("a.lfxproj", self.old(3, behind=True), indent=indent))
            layers = [node["ChildGraph"] for node in walk(document) if node.get("Kind") == "ParticleConstraintLayer"]
            self.assertEqual(len(layers), 2)  # The document and its edit history.
            for layer in layers:
                self.assertEqual([node["Name"] for node in layer["Nodes"]], ["Shape 0", "Shape 1", "Shape 2", "Rope solver"])
                self.assertEqual([(edge["SourceNodeId"], edge["TargetNodeId"]) for edge in layer["Connections"]],
                                 [(above["Id"], below["Id"]) for above, below in zip(layer["Nodes"], layer["Nodes"][1:])])
            for update in (node["ChildGraph"] for node in walk(document) if node.get("Kind") == "CpuParticleUpdate"):
                names = {node["Id"]: node["Kind"] for node in update["Nodes"]}
                self.assertFalse({SOLVER, SHAPE} & set(names.values()))
                last, = (edge for edge in update["Connections"] if names[edge["TargetNodeId"]] == "CpuParticleSetAge")
                self.assertEqual((names[last["SourceNodeId"]], last["SourcePortId"]), ("CpuParticleAttributesOutput", "then"))

    def test_a_card_that_does_not_always_run_is_refused(self):
        def port(update, solver):
            next(edge for edge in update["Connections"] if edge["TargetNodeId"] == solver["Id"])["SourcePortId"] = "true"

        def loose(update, solver):
            update["Connections"] = [edge for edge in update["Connections"] if edge["TargetNodeId"] != solver["Id"]]

        def grouped(update, solver):
            update["Nodes"].remove(solver)
            loose(update, solver)
            update["Nodes"].append({**solver, "Id": "00000000-0000-4000-8000-00000000000b", "Kind": "GraphGroup", "Name": "Group",
                                    "ChildGraph": {"Nodes": [solver], "Connections": []}})
        for change in (port, loose, grouped):
            document = self.old()
            for update in [node["ChildGraph"] for node in walk(document) if node.get("Kind") == "CpuParticleUpdate"]:
                change(update, next(node for node in update["Nodes"] if node["Kind"] == SOLVER))
            path = self.write("a.lfxproj", document)
            before, result = path.read_bytes(), run(path)
            self.assertEqual((result.returncode, path.read_bytes()), (1, before), change.__name__)
            self.assertIn("'Rope solver'", result.stderr)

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
        result = run("--dry-run", ROOT / "Editor/Assets/Samples")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 of ", result.stdout)


if __name__ == "__main__":
    unittest.main()
