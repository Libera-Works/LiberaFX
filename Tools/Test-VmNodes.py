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

    def test_a_pin_that_moves_in_the_file_of_a_node(self):
        """The operands are found by name, or the move is refused. So no change that looks like layout makes b - a out of a - b."""
        gpu = GpuNodes()
        gpu.setUp()
        def read(known):
            found = {("cpu", node["kind"]): (node["op"], node["operands"], node["forms"]) for node in vm_nodes.read(self.catalogue, known)}
            found.update({("gpu", node["kind"]): (node["op"], node["operands"]) for node in vm_nodes.read(self.catalogue, known, "gpu", gpu.operators)})
            for node in vm_nodes.read(self.catalogue, known, "picture"):
                pins = [port["id"] for port in known[node["kind"]].get("inputPorts") or []]
                found["picture", node["kind"]] = node["step"], [pins[index] for index in node["operands"]]
            vm_nodes.check_calls(self.catalogue, known)
            return found
        shipped, moved, refused = read(NODES), 0, set()
        for name in sorted({name for _, name in shipped} | {name for name, node in NODES.items() if node.get("runtime")}):
            for side in ("inputPorts", "outputPorts"):
                ports = NODES[name].get(side) or []
                for first in range(len(ports) - 1):
                    if any(port.get("category", "Parameter") != "Parameter" for port in ports[first:first + 2]):
                        continue
                    changed = [*ports[:first], ports[first + 1], ports[first], *ports[first + 2:]]
                    moved += 1
                    try:
                        self.assertEqual(read({**NODES, name: {**NODES[name], side: changed}}), shipped, name)
                        self.assertEqual(side, "inputPorts", name)  # no list says which output is which, so a move there is always refused
                    except vm_catalogue.Problem as problem:
                        self.assertIn(name, str(problem))
                        refused.add((name, side))
        self.assertGreater(moved, 200)
        self.assertTrue({(name, "inputPorts") for name in ("Pow", "Lerp", "Clamp", "ComposeVector4", "QuaternionSlerp", "CpuParticleCustomWrite")} <= refused)
        self.assertTrue({(name, "outputPorts") for name in ("BreakVector3", "MatrixAxes", "DecomposeTransform", "CollideBox")} <= refused)
        self.assertFalse({(name, "inputPorts") for name in ("Subtract", "Divide", "TransformPoint", "MatrixMultiply", "ImageSubtract")} & refused)

    def test_other_names_than_the_operation_has(self):
        self.entry("MatrixMultiply")["cpu"]["nodes"] = ["MatrixMultiply"]
        self.refused("MatrixMultiply, cpu, nodes, 'MatrixMultiply'", "its pins are parent, local", "the operation takes a, b", "'inputs'")

    def test_each_call_names_its_pins_in_order(self):
        def refuse(change, *texts):
            self.setUp()
            change(self.entry("CallParameter")["cpu"]["pins"])
            with self.assertRaises(vm_catalogue.Problem) as caught:
                vm_nodes.check_calls(self.catalogue, self.nodes)
            for text in ("Operations.json: CallParameter, pins", *texts):
                self.assertIn(text, str(caught.exception))
        refuse(lambda pins: pins["a, b"].remove("Pow"), "'Pow'", "no line", "a, b")
        refuse(lambda pins: pins["a, b, c"].append("Pow"), "'Pow'", "there twice")
        refuse(lambda pins: pins["a, b"].append("Powe"), "nearest known name is 'Pow'")
        refuse(lambda pins: pins.update({"b, a": [pins["a, b"].pop(pins["a, b"].index("Pow"))]}), "'Pow'", "its file has a, b")

    def test_names_of_what_a_call_uses(self):
        def refuse(operation, node, uses, *texts):
            self.setUp()
            next(item for item in self.entry(operation)["cpu"]["nodes"] if item["node"] == node)["uses"] = uses
            self.refused(f"'{node}'", *texts)
        refuse("ReadAttribute", "CpuParticlePosition", ["reads Postion"], "'Postion'", "nearest known name is 'Position'")
        refuse("ReadAttribute", "CpuParticleStepDelta", ["uniform deltaTme"], "nearest known name is 'deltaTime'")
        refuse("CallParameter", "CpuParticleSpawnIndex", ["reads Age"], "stands under ReadAttribute")
        for operation, node in [("ReadAttribute", "CpuParticlePosition"), ("CallSignal", "CpuParticleSetPosition")]:
            self.setUp()
            nodes = self.entry(operation)["cpu"]["nodes"]
            nodes.remove(next(item for item in nodes if item["node"] == node))
            with self.assertRaises(vm_catalogue.Problem) as caught:
                vm_nodes.read(self.catalogue, self.nodes)
                vm_nodes.ahead(self.catalogue, self.nodes)
                vm_nodes.check_calls(self.catalogue, self.nodes)
            self.assertIn(f"'{node}'", str(caught.exception))

    def test_nodes_that_no_target_reads(self):
        """The graph of a picture has nodes of its own, so "nodes" beside a lone "picture" would be read by nobody."""
        entry = next(item for item in self.catalogue.operations if "picture" in item and "cpu" not in item and "gpu" not in item)
        entry["nodes"] = ["Nonsense"]
        self.refused(f"{entry['id']}: 'nodes'", "under 'picture'")

    def test_the_operands_of_some_nodes(self):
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
        self.nodes["TransformPoint"] = {**NODES["TransformPoint"], "inputPorts": [{**port, "portType": "FloatX3"} for port in NODES["TransformPoint"]["inputPorts"]]}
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

    def test_each_call_says_whether_it_may_be_calculated_ahead(self):
        found = vm_nodes.ahead(self.catalogue, self.nodes)
        self.assertTrue({"Max", "Fraction", "NormalizeVector3", "LengthVector3", "CrossVector3", "Lerp", "Step"} <= set(found))
        self.assertEqual((found["Max"], found["Sqrt"]), (False, True))
        self.assertFalse({"RandomFloat", "QuaternionSlerp", "QualityTier", "DeltaTime", "CpuParticlePosition", "EmitterRate"} & set(found))
        call = self.entry("CallParameter")["cpu"]

        def refused(*texts):
            with self.assertRaises(vm_catalogue.Problem) as caught:
                vm_nodes.ahead(self.catalogue, self.nodes)
            for text in ("Operations.json: CallParameter", *texts):
                self.assertIn(text, str(caught.exception))

        self.nodes["NewCall"] = self.nodes["Max"]
        refused("'NewCall' is a call and has no answer")
        del self.nodes["NewCall"]
        call["notAhead"]["random numbers"].append("Max")
        refused("'Max': it has an answer already, in 'its inputs alone decide the value'")
        call["notAhead"]["random numbers"][-1] = "CpuParticlePosition"
        refused("it has an answer already, in 'uses'")
        call["notAhead"]["random numbers"][-1] = "RandomFlat"
        refused("The nearest known name is 'RandomFloat'")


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


class PictureNodes(unittest.TestCase):
    """The nodes of a picture that are exactly one step."""
    def setUp(self):
        self.catalogue = copy.deepcopy(CATALOGUE)

    def read(self, known=NODES):
        return {node["kind"]: (node["row"], node["step"], node["operands"]) for node in vm_nodes.read(self.catalogue, known, "picture")}

    def refused(self, name, item, text, known=NODES):
        self.setUp()
        entry = next(entry for entry in self.catalogue.operations if entry["id"] == name)
        entry["picture"].setdefault("nodes", []).append(item)
        with self.assertRaises(vm_catalogue.Problem) as caught:
            self.read(known)
        self.assertIn(f"Operations.json: {name}, picture, nodes", str(caught.exception))
        self.assertIn(text, str(caught.exception))

    def test_which_nodes_and_their_operands(self):
        """Divide and Clamp are not here: a pin without a wire reads a value of the node. PictureMathsTests holds the order of their operands."""
        self.assertEqual(self.read(), {
            "ImageAdd": ("Add", "Add", [0, 1]), "ImageSubtract": ("Subtract", "Subtract", [0, 1]), "ImageMultiply": ("Multiply", "Multiply", [0, 1]), "ImageMin": ("Min", "Min", [0, 1]),
            "ImageMax": ("Max", "Max", [0, 1]), "ImageAlphaMask": ("AlphaMask", "AlphaMask", [0, 1]), "ImageComposeVector4": ("ComposeVector4", "Compose", [0, 1, 2, 3]),
            "ImageAbs": ("Abs", "Abs", [0]), "ImageFraction": ("Fraction", "Frac", [0]), "ImageSin": ("Sin", "Sin", [0]), "ImageCos": ("Cos", "Cos", [0]),
            "ImageSaturate": ("Saturate", "Saturate", [0]), "ImageTime": ("Time", "Time", [])})

    def test_wrong_entries(self):
        for name, item, text in [("Divide", "ImageDivide", "the value 'b'"), ("Clamp", "ImageClamp", "the value 'b'"), ("Lerp", "ImageLerp", "the value 'blend'"), ("Cos", "ImageSin", "there twice"),
                                 ("Sin", "ImageSinn", "nearest known name is 'ImageSin'"), ("Sqrt", "Sqrt", "no node of a picture"), ("Lerp", "ImagePolarUV", "has the value")]:
            with self.subTest(item):
                self.refused(name, item, text)
        known = copy.deepcopy(NODES)
        known["ImageNew"] = {**known["ImageAdd"], "kind": "ImageNew"}
        self.refused("Sqrt", "ImageNew", "it gives 2 operands, and the step takes 1", known)

    def test_a_new_node_needs_its_file_and_the_catalogue(self):
        known = copy.deepcopy(NODES)
        known["ImageSqrt"] = {**known["ImageSin"], "kind": "ImageSqrt", "pixelOperator": "libera.nodes.image/Sqrt"}
        next(entry for entry in self.catalogue.operations if entry["id"] == "Sqrt")["picture"]["nodes"] = ["ImageSqrt"]
        self.assertEqual(self.read(known)["ImageSqrt"], ("Sqrt", "Sqrt", [0]))


if __name__ == "__main__":
    unittest.main()
