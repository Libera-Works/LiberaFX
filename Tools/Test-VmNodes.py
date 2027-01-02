"""Tests that the catalogue of the operations names the nodes of the CPU, and that a wrong entry is refused (#648, Tools/liberatools/vm_nodes.py)."""
import copy
import json
import pathlib
import re
import unittest

from liberatools import gpu_operators, vm_catalogue, vm_nodes

ROOT = pathlib.Path(__file__).resolve().parent.parent
CATALOGUE = vm_catalogue.load(ROOT / "Editor/Assets/Vm/Operations.json")
NODES = vm_nodes.definitions(ROOT / "Editor/Assets/Nodes")


class Nodes(unittest.TestCase):
    def setUp(self):
        self.catalogue, self.nodes = copy.deepcopy(CATALOGUE), dict(NODES)

    def read(self):
        return {node["kind"]: node for node in vm_nodes.read(self.catalogue, self.nodes)}

    def entry(self, name):
        return next(item for item in self.catalogue.operations if item["id"] == name)

    def refused(self, *texts):
        with self.assertRaises(vm_catalogue.Problem) as caught:
            self.read()
        for text in ("Operations.json: ", *texts):
            self.assertIn(text, str(caught.exception))

    def test_shipped_files_agree(self):
        found = self.read()
        self.assertEqual((found["AddVector3"]["op"], found["AddVector3"]["forms"]), ("Add", ["AddF3"]))
        self.assertEqual(found["MatrixMultiply"]["forms"], ["MatrixMultiplyM33", "MatrixMultiplyM34", "MatrixMultiplyM44"])
        self.assertEqual(found["TransformPoint"]["forms"], ["TransformPointM34", "TransformPointM44", "TransformPointM33"])  # not the form without w
        self.assertEqual(found["BreakVector3"]["forms"], [])
        self.assertEqual(found["CpuParticleMove"]["uses"][2], ("Uniform", "deltaTime"))

    def test_the_order_of_operands_that_matters(self):
        """Without "inputs" an entry takes the pins in the order of the node's file: a pin that moves there must show here."""
        found = self.read()
        pair = [(name, name) for name in ("a", "b")]
        for kind in ("Subtract", "Divide"):
            for node in (kind, *(f"{kind}Vector{width}" for width in (2, 3, 4)), f"Int32{kind}"):
                self.assertEqual(found[node]["operands"], pair, node)
        for node, pins in {"MatrixMultiply": ["parent", "local"], "MatrixCompose": ["row0", "row1", "row2", "row3"], "TransformPoint": ["matrix", "point"],
                           "TransformDirection": ["matrix", "direction"], "Transform": ["position", "rotation", "scale", None],
                           **{f"LogicRuntimeSelect{name}": ["number", "limit", "below", "reached"] for name in ("Float", "Vector2", "Vector3", "Vector4", "Color", "Matrix")}}.items():
            self.assertEqual([pin for pin, _ in found[node]["operands"]], pins, node)

    def test_a_node_that_reads_other_particles_says_so(self):
        names = {name for name, node in self.nodes.items() if node.get("runtime") and name.startswith(("CpuParticleNeighbor", "CpuParticleReadById"))}
        self.assertEqual(names, {name for name, node in self.read().items() if ("ReadsOthers", None) in node["uses"]})

    def test_a_value_finds_its_wire(self):
        found = self.read()
        self.assertEqual([found[name]["operands"] for name in ("Float", "BoolToFloat", "SpawnInputFloat", "MaskVector2")],
                         [[("", "value")], [("a", "value")], [(None, "value")], [("a", None), (None, "channels")]])

    def test_an_unknown_node(self):
        self.entry("Subtract")["nodes"].append("SubtractVector5")
        self.refused("Subtract, nodes, 'SubtractVector5'", "no such standard node", "nearest known name is 'SubtractVector")

    def test_a_node_named_twice(self):
        self.entry("Subtract")["nodes"].append("Add")
        self.refused("Subtract, nodes, 'Add'", "there twice, also in Add, nodes")

    def test_operands(self):
        move = self.entry("Divide")["nodes"]
        for inputs, texts in [(["a"], ["it gives 1 operands, and the operation takes 2"]), (["a", "bb"], ["no pin and no value 'bb'", "nearest known name is 'b'"]),
                              (["a", "a"], ["names something twice"]), ([], ["is a list of texts"])]:
            with self.subTest(inputs):
                move[0] = {"node": "Divide", "inputs": inputs}
                self.refused("Divide, nodes, 'Divide'", *texts)

    def test_types_that_no_form_takes(self):
        self.entry("Mask")["cpu"]["nodes"][0]["inputs"] = ["channels", "a"]
        self.refused("Mask, cpu, nodes, 'MaskVector2'", "no form of the operation takes")
        self.setUp()
        self.nodes["TransformPoint"] = {**NODES["TransformPoint"], "inputPorts": NODES["TransformPoint"]["inputPorts"][::-1]}  # the file of a node changes, and the operation would without a word
        self.refused("TransformPoint, cpu, nodes, 'TransformPoint'", "no form of the operation takes")

    def test_calls(self):
        def refuse(name, place, change, text):
            with self.subTest(str(change)):
                self.setUp()
                nodes = self.entry(name)["cpu"]["nodes"]
                nodes[place:place + 1] = [change]
                self.refused(text)

        end = 1000  # one more entry
        refuse("CallParameter", end, "MatrixRuntimeBoundaryX", "no such standard node")
        refuse("CallParameter", end, {"node": "Sin"}, "here stand only its 'uses'")
        refuse("CallParameter", end, {"node": "Sin", "uses": ["sees others"]}, "'sees others' in 'uses'")
        refuse("CallSignal", end, {"node": "Sin", "uses": ["reads others"]}, "has the execution 'signal'")
        refuse("Move", end, "Abs", "a node with a 'runtime' is a call")
        refuse("Move", 0, {"node": "Float", "uses": ["reads others"]}, "only a call has 'uses'")

    def test_words(self):
        self.entry("Move")["cpu"]["nodes"][0] = {"node": "Float", "input": ["value"]}
        self.refused("unknown word 'input'", "nearest known name is 'inputs'")
        self.setUp()
        self.entry("Move")["cpu"]["nodes"][0] = 3
        self.refused("an entry is the name of a node")


class GpuNodes(unittest.TestCase):
    """The nodes that are one operator of a GPU Render Graph."""
    def setUp(self):
        self.catalogue = copy.deepcopy(CATALOGUE)
        pack = json.loads((ROOT / "Converter/Gpu.Nodes/operators.json").read_text(encoding="utf-8"))
        self.operators = {item["id"]: item for item in gpu_operators.operators(CATALOGUE.gpu_numbers(), pack)}

    def read(self):
        return {node["kind"]: (node["op"], [pin for pin, _ in node["operands"]]) for node in vm_nodes.read(self.catalogue, NODES, "gpu", self.operators)}

    def entry(self, name):
        return next(item for item in self.catalogue.operations if item["id"] == name)

    def refused(self, *texts):
        with self.assertRaises(vm_catalogue.Problem) as caught:
            self.read()
        for text in ("Operations.json: ", *texts):
            self.assertIn(text, str(caught.exception))

    def test_the_order_of_operands_that_matters(self):
        found = self.read()
        for node, wanted in {"SubtractVector2": ("Sub", "ab"), "Divide": ("Div", "ab"), "Modulo": ("Mod", "ab"), "Pow": ("Pow", "ab"), "MathRuntimeFastPow": ("FPow", "ab"), "ATan2": ("FAtan2", "ab"),
                             "MathRuntimeFastATan2": ("FAtan2", "ab"), "LerpVector3": ("Lerp", "abc"), "Clamp": ("Clamp", "abc"), "Smoothstep": ("Smoothstep", "bca"), "CrossVector3": ("Cross", "ab"),
                             "Mad": ("Mad", "abc"), "ComposeVector4": ("Compose", "rgba")}.items():
            self.assertEqual(found[node], (wanted[0], list(wanted[1])), node)

    def test_the_operation_names_nodes_only_for_targets_that_it_has(self):
        self.assertIn("AddVector2", self.read())
        del self.entry("Add")["gpu"]
        self.assertNotIn("AddVector2", self.read())

    def test_a_node_named_twice(self):
        self.entry("Add")["gpu"]["nodes"] = ["Add"]
        self.refused("Add, gpu, nodes, 'Add'", "also in Add, nodes")
        self.setUp()
        self.entry("Cos")["gpu"]["nodes"].append("Sin")
        self.refused("nodes, 'Sin'", "Cos, gpu, nodes", "Sin, gpu, nodes")

    def test_wrong_entries(self):
        for name, change, text in [("Sin", "Sine", "nearest known name is 'Sin'"), ("Sin", "Mad", "it gives 3 operands, and the operator takes 1"), ("Cross", "ImagePolarUV", "takes Float3"),
                                   ("Sin", {"node": "Abs", "uses": ["reads Age"]}, "only a call of the CPU"), ("Sin", {"node": "Float", "inputs": ["value"]}, "has no pin")]:
            with self.subTest(str(change)):
                self.setUp()
                self.entry(name)["gpu"]["nodes"] = [change]
                self.refused(text)
        self.setUp()
        self.operators["Sin"]["renderGraph"] = False
        self.refused("may not use the operator 'Sin'")

    def test_the_nodes_that_are_a_formula(self):
        """GpuRenderGraph.Nodes.cs takes each formula of Formulas.lsl whose name is a node with a runtime. One more is a decision: write it here."""
        formulas = re.findall(r'^\s+\("(\w+)", \[', (ROOT / "Converter/Gpu/VmFormulas.generated.cs").read_text(encoding="utf-8"), re.M)
        self.assertEqual({name for name in formulas if NODES.get(name, {}).get("runtime")},
                         {"DegToRad", "RadToDeg", "Tan", "Truncate", "InverseLerp", "Step", "Exp2", "Log10", "Floor"})
        self.assertFalse(set(formulas) & self.read().keys())


if __name__ == "__main__":
    unittest.main()
