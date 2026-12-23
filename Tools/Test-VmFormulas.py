#!/usr/bin/env python3
"""Tests Tools/Write-VmFormulas.py (#395): what it makes of an operation, and that a wrong description is refused by name."""
import importlib.util
import pathlib
import unittest

TOOL = pathlib.Path(__file__).resolve().parent / "Write-VmFormulas.py"
spec = importlib.util.spec_from_file_location("write_vm_formulas", TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

NUMBERS = {"Half": 7, "Step": 8}
HALF = "// operation Half: node 1\n// tolerance: 0\nfloat LiberaFormulaHalf(float x) { return x * 0.5; }\n"
STEP = ("// operation Step: node 2\n// packet: edge, x\n// allowed: edge != 1.0e-3\n// tolerance: 4\n"
        "float LiberaFormulaStep(float x, float edge)\n{\n    return x > edge ? 1.0 : 0.0;\n}\n")


class Formulas(unittest.TestCase):
    def refuse(self, text, part):
        with self.assertRaisesRegex(tool.Problem, part):
            tool.parse(text, NUMBERS)

    def test_both_forms(self):
        operations = tool.parse(HALF + "\n" + STEP, NUMBERS)
        cpu, gpu = tool.render_cpu(operations), tool.render_gpu(operations)
        self.assertIn("inline float LiberaFormulaHalf(float x) { return x * 0.5f; }", cpu)
        self.assertIn("static bool allowed(float) noexcept { return true; }", cpu)
        self.assertIn("static bool allowed(float, float edge) noexcept { return edge != 1.0e-3f; }", cpu)
        self.assertIn('{"Step", 2, 8, 2, {1, 0}, 4},', cpu)
        self.assertIn("float LiberaGpuStep(float edge, float x)", gpu)
        self.assertIn("LiberaFinite(x) && LiberaFinite(edge) && edge != 1.0e-3 ? LiberaFormulaStep(x, edge) : 0.0;", gpu)
        self.assertNotIn("0.5f", gpu)

    def test_refused(self):
        self.refuse(HALF.replace("// tolerance: 0\n", ""), "Half: tolerance")
        self.refuse(HALF + HALF, "same name")
        self.refuse(HALF + STEP.replace("node 2", "node 1"), "same node")
        self.refuse(HALF.replace("Half", "Third"), "Third: no GPU instruction")
        self.refuse(STEP.replace("packet: edge, x", "packet: edge, y"), "Step: packet")
        self.refuse(HALF.replace("(float x)", "(float2 x)"), "Half: parameter 'float2 x'")
        self.refuse("float LiberaFormulaHalf(float x) { return x; }\n", "directly above")
        self.refuse("// operation Half: node 1\n", "no function follows")
        self.refuse(STEP.rstrip("}\n"), "Step: the function has no end")
        self.refuse("float other;\n", "only described functions")

    def test_the_checked_in_files_are_current(self):
        operations = tool.parse(tool.SOURCE.read_text(encoding="utf-8"), tool.gpu_numbers())
        for target, content in ((tool.CPU_TARGET, tool.render_cpu(operations)), (tool.GPU_TARGET, tool.render_gpu(operations))):
            self.assertEqual(target.read_text(encoding="utf-8"), content, f"{target.name} is old: run python Tools/Write-VmFormulas.py")


if __name__ == "__main__":
    unittest.main()
