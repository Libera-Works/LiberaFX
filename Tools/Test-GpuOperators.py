"""Tests the check between Converter/Gpu.Nodes/operators.json and Editor/Assets/Vm/Operations.json (#318)."""
import copy
import json
import pathlib
import tempfile
import unittest
from importlib import util

from liberatools import gpu_operators, operation_names, vm_catalogue

ROOT = pathlib.Path(__file__).resolve().parent.parent
GPU = vm_catalogue.load(ROOT / "Editor/Assets/Vm/Operations.json").gpu_numbers()
PACK = json.loads((ROOT / "Converter/Gpu.Nodes/operators.json").read_text(encoding="utf-8"))


class Operators(unittest.TestCase):
    def setUp(self):
        self.gpu, self.pack = copy.deepcopy(GPU), copy.deepcopy(PACK)

    def entry(self, name):
        return next(item for item in self.pack["operators"] if item["id"] == name)

    def refused(self, text):
        with self.assertRaises(gpu_operators.Problem) as caught:
            gpu_operators.operators(self.gpu, self.pack)
        self.assertIn(text, str(caught.exception))

    def test_shipped_files_agree(self):
        found = {item["id"]: item for item in gpu_operators.operators(self.gpu, self.pack)}
        self.assertEqual((found["Add"]["op"], found["FCurve"]["op"]), (3, 44))
        self.assertNotIn("WriteAttribute", found)
        self.assertEqual(found["TransformPoint"]["inputs"][0]["default"], gpu_operators.IDENTITY)
        self.assertEqual((found["Random"]["minInputs"], found["Random"]["maxInputs"]), (1, 3))

    def test_an_operator_without_data_or_number(self):
        for name in ("Add", "Spring"):
            with self.subTest(name):
                self.setUp()
                self.pack["operators"].remove(self.entry(name))
                self.refused(f"operators.json has no {name}")
        self.setUp()
        self.entry("Add")["id"] = "Plus"
        self.refused("no Add")
        self.setUp()
        self.gpu["opcodes"] = [item for item in self.gpu["opcodes"] if item["id"] != "Add"]
        self.refused("has Add, which has no number")

    def test_a_number_or_name_taken_twice(self):
        self.gpu["opcodes"].append({"op": 44, "id": "New"})
        self.refused("44 is there twice")
        self.setUp()
        self.pack["operators"].append(self.entry("Add"))
        self.refused("the id Add")
        self.setUp()
        self.entry("Add")["dslName"] = "sub"
        self.refused("the dslName sub")

    def test_an_instruction_has_four_operands(self):
        self.entry("Add")["maxInputs"] = 5
        self.refused("an instruction has 4 operands")

    def test_render_nodes(self):
        nodes = {"Smoothstep": {"inputPorts": [{"id": "a"}, {"id": "b"}, {"id": "c"}]}, "Sin": {"inputPorts": [{"id": "a"}]}}

        def check(*entries):
            found = gpu_operators.operators(self.gpu, {"schemaVersion": 1, "operators": [
                {**item, "renderNodes": [entry for name, entry in entries if name == item["id"]]} for item in self.pack["operators"]]})
            return gpu_operators.render_nodes(found, nodes)

        order = {"node": "Smoothstep", "inputs": ["b", "c", "a"]}
        self.assertEqual(check(("Sin", "Sin"), ("Smoothstep", order)), [("Sin", "Sin", ["a"]), ("Smoothstep", "Smoothstep", ["b", "c", "a"])])
        for text, entries in [("no such node", [("Sin", "Sine")]), ("input ports are a", [("Sin", {"node": "Sin", "inputs": ["x"]})]),
                              ("3 inputs do not fit", [("Sin", "Smoothstep")]), ("two operators", [("Sin", "Sin"), ("Cos", "Sin")])]:
            with self.subTest(text), self.assertRaises(gpu_operators.Problem) as caught:
                check(*entries)
            self.assertIn(text, str(caught.exception))

    def test_wrong_data(self):
        changes = [("unknown typo", lambda item: item.update(typo=1)), ("unknown type", lambda item: item["inputs"][0].update(type="float")),
                   ("default needs", lambda item: item["inputs"][0].update(default=[0, 1])),
                   ("outside min..max", lambda item: item["inputs"][0].update(min=1)),
                   ("have one id", lambda item: item["inputs"][1].update(id="a")), ("do not fit", lambda item: item.update(minInputs=3)),
                   ("no typePolicy", lambda item: item.pop("typePolicy")), ("no inputs", lambda item: item.pop("inputs"))]
        for text, change in changes:
            with self.subTest(text):
                self.setUp()
                change(self.entry("Add"))
                self.refused(text)


class Interpreter(unittest.TestCase):
    """#392: the cases of the shaders every engine runs and the operations of the catalogue are one set."""
    def problems(self, shader, old="", new=""):
        spec = util.spec_from_file_location("write_vm_operations", ROOT / "Tools/Write-VmOperations.py")
        tool = util.module_from_spec(spec)
        spec.loader.exec_module(tool)
        catalogue = vm_catalogue.load(tool.SOURCE)
        with tempfile.TemporaryDirectory() as folder:
            for relative in [*tool.GPU_INTERPRETERS, tool.PIXEL_INTERPRETER, *tool.CORE_PACKET_READERS]:
                text = (ROOT / relative).read_text(encoding="utf-8")
                if relative.endswith("/" + shader):
                    self.assertIn(old, text)
                    text = text.replace(old, new)
                target = pathlib.Path(folder, relative)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(text, encoding="utf-8")
            tool.ROOT = pathlib.Path(folder)
            return tool.scan_interpreters(catalogue) + tool.scan_core(catalogue)

    def test_the_shipped_shaders_and_the_catalogue_agree(self):
        self.assertEqual(self.problems("GpuParticle.lsl"), [])

    def test_a_case_that_went_missing_is_named(self):
        self.assertEqual(self.problems("GpuParticle.lsl", "op == LIBERA_OP_SCENE_DEPTH", "false"),
                         ["GPU operation SceneDepth (55) is not handled by the particle interpreter"])
        self.assertEqual(self.problems("PixelInterpreter.lsl", "case LIBERA_STEP_CHECKER:", "default:"),
                         ["Checker (1034) is not handled by Core/Shared/Shaders/Procedural/PixelInterpreter.lsl"])

    def one(self, found, text):
        self.assertEqual(len(found), 1, found)
        self.assertIn(text, found[0])

    def test_a_case_without_an_operation_is_named(self):
        case = "op == LIBERA_OP_SCENE_DEPTH"
        self.one(self.problems("GpuParticle.lsl", case, case + " || op == LIBERA_OP_NOTHING"), "NOTHING is no GPU operation")
        self.one(self.problems("PixelInterpreter.lsl", "case LIBERA_STEP_CHECKER:", "case LIBERA_STEP_CHECKER: case LIBERA_STEP_NOTHING:"), "NOTHING is no step of a picture")

    def test_a_number_in_the_place_of_a_name_is_named(self):
        case = "op == LIBERA_OP_SCENE_DEPTH"
        self.one(self.problems("GpuParticle.lsl", case, case + " || op == 999u"), "an operation is a number here")
        self.one(self.problems("PixelInterpreter.lsl", "case LIBERA_STEP_CHECKER:", "case LIBERA_STEP_CHECKER: case 999u:"), "an operation is a number here")

    def test_a_name_in_a_comment_handles_nothing(self):
        case = "if (op == LIBERA_STEP_SIN)"
        self.one(self.problems("PixelInterpreter.lsl", case, "if (false) // LIBERA_STEP_SIN\n"), "Sin (7) is not handled")

    def test_the_checks_of_core_name_operations(self):
        self.one(self.problems("LbGpuBatch.cpp", "op == Op::EmitEvent", "op == 69"), "an operation is a number here")
        self.one(self.problems("LbGpuBatch.cpp", "op <= Op::PointSetCount", "op <= Op::CurveLut"), "have a gap")

    def test_a_range_with_a_gap_is_named(self):
        found = self.problems("GpuInterpreterCore.lsl", "op <= LIBERA_OP_F_POW", "op <= LIBERA_OP_EASE_SPEEDS")
        self.assertTrue(found and all("have a gap at 78" in problem for problem in found), found)


class Catalogue(unittest.TestCase):
    """Editor/Assets/Vm/Operations.json: what the reader refuses."""
    def refused(self, text, name, change):
        data = json.loads((ROOT / "Editor/Assets/Vm/Operations.json").read_text(encoding="utf-8"))
        change(next(entry for entry in data["operations"] if entry["id"] == name))
        with self.assertRaises(vm_catalogue.Problem) as caught:
            vm_catalogue.Catalogue(data)
        self.assertIn(text, str(caught.exception))

    def test_wrong_entries(self):
        for text, name, change in (
                ("there twice", "Sin", lambda entry: entry.update(id="Cos")), ("unknown typo", "Sin", lambda entry: entry.update(typo=1)),
                ("unknown flags", "Sin", lambda entry: entry.update(flags=["fast"])), ("unknown type", "Sin", lambda entry: entry.update(inputs="value: Half")),
                ("one number or one name", "Sin", lambda entry: entry["gpu"].update(number=8)), ("a gap or a double", "Sin", lambda entry: entry["cpu"].update(forms=["900 Sin: Float -> Float"])),
                ("does not fit the input", "Sin", lambda entry: entry["cpu"].update(forms=[entry["cpu"]["forms"][0].replace(": Float ->", ": Int ->")])),
                ("is the GPU's", "Sin", lambda entry: entry["picture"].update(number=99)), ("no target", "Tan", lambda entry: entry.pop("cpu"))):
            with self.subTest(text):
                self.refused(text, name, change)

    def test_numbers_of_packs(self):
        for number in (-1, 1024):
            self.refused("not in 0..1023", "Sin", lambda entry, number=number: entry["gpu"].update(number=number))
        data = json.loads((ROOT / "Editor/Assets/Vm/Operations.json").read_text(encoding="utf-8"))
        data["gpuWithoutInstruction"]["operators"][0]["number"] = 1024
        with self.assertRaisesRegex(vm_catalogue.Problem, "not in 0..1023"):
            vm_catalogue.Catalogue(data)


class OperationNames(unittest.TestCase):
    def problems(self, text):
        return operation_names.problems("X.lsl", text)

    def test_names_stand_where_an_operation_is_meant(self):
        self.assertEqual([], self.problems("switch (op) { case LIBERA_OP_ADD: a = 1; }\nswitch (slot)\n{\n  case 0u: b = 1; // case LIBERA_OP_ADD: is only a comment\n}\nif (op == LIBERA_OP_ADD) c = 1;"))

    def test_an_operation_as_a_number_is_found(self):
        self.assertIn("X.lsl:3: an operation is a number", self.problems("switch (op)\n{\n  case 3u: a = 1;\n}")[0])

    def test_a_texture_slot_with_the_name_of_an_operation_is_found(self):
        self.assertIn("X.lsl:2: LIBERA_OP_CONSTANT is the name of an operation, but 'textureIndex' is none", self.problems("switch (textureIndex) {\n  case LIBERA_OP_CONSTANT: return 1; }")[0])
        self.assertIn("'slot' is no operation", self.problems("if (slot == LIBERA_OP_ADD) a = 1;")[0])


if __name__ == "__main__":
    unittest.main()
