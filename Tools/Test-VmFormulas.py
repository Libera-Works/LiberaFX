#!/usr/bin/env python3
"""Tests Tools/Write-VmFormulas.py (#395): what it makes of an operation, and that a wrong description is refused by name."""
import importlib.util
import pathlib
import unittest

TOOL = pathlib.Path(__file__).resolve().parent / "Write-VmFormulas.py"
spec = importlib.util.spec_from_file_location("write_vm_formulas", TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

NUMBERS = {"Half": 7, "Step": 8, "Mix": 9}
HALF = "// operation Half: node 1\n// tolerance: 0\nfloat LiberaFormulaHalf(float x) { return x * 0.5; }\n"
STEP = ("// operation Step: node 2\n// packet: edge, x\n// allowed: edge != 1.0e-3\n// tolerance: 4\n"
        "float LiberaFormulaStep(float x, float edge)\n{\n    return x > edge ? 1.0 : 0.0;\n}\n")
MIX = ("// operation Mix: node 3\n// packet: x, y, t = 0.5\n// shared: t\n// allowed: t >= 0.0\n// error: DivideByZero\n// terms: abs(x) + abs(y * t)\n"
       "// tolerance: 2\nfloat LiberaFormulaMix(float x, float y, float t) { return x + y * t; }\n")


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
        self.assertIn('{"Step", 2, 8, 2, 2, {1, 0}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 4},', cpu)
        self.assertIn("float LiberaGpuStep(float edge, float x)", gpu)
        self.assertIn("float value = LiberaFinite(edge) && LiberaFinite(x) && edge != 1.0e-3 ? LiberaFormulaStep(x, edge) : 0.0;", gpu)
        self.assertIn("return LiberaFinite(value) ? value : 0.0;", gpu)
        self.assertNotIn("0.5f", gpu)

    def test_an_input_that_the_gpu_does_not_have(self):
        operations = tool.parse(MIX, NUMBERS)
        cpu, gpu = tool.render_cpu(operations), tool.render_gpu(operations)
        self.assertIn('{"Mix", 3, 9, 3, 2, {0, 1}, 2, 0.5f, false, Result::DivideByZero, Mix::termsOf, 2},', cpu)
        self.assertIn("static constexpr bool kShared = true;", cpu)
        self.assertIn("static float terms(float x, float y, float t) noexcept { return abs(x) + abs(y * t); }", cpu)
        self.assertIn("float LiberaGpuMix(float x, float y)\n{\n    float t = 0.5;\n", gpu)

    def test_a_finite_result_is_not_looked_at_again(self):
        gpu = tool.render_gpu(tool.parse(HALF.replace("// tolerance", "// result: finite\n// tolerance"), NUMBERS))
        self.assertIn("return LiberaFinite(x) ? LiberaFormulaHalf(x) : 0.0;", gpu)

    def test_refused(self):
        self.refuse(HALF.replace("// tolerance: 0\n", ""), "Half: tolerance")
        self.refuse(HALF + HALF, "same name")
        self.refuse(HALF + STEP.replace("node 2", "node 1"), "same node")
        self.refuse(HALF.replace("Half", "Third"), "Third: no GPU instruction")
        self.refuse(STEP.replace("packet: edge, x", "packet: edge, y"), "Step: packet")
        self.refuse(MIX.replace("t = 0.5", "t = half"), "Mix: packet: 'half' is not a number")
        self.refuse(MIX.replace("shared: t", "shared: x"), "Mix: shared must be the last")
        self.refuse(MIX.replace("DivideByZero", "Busy"), "Mix: error must be one of")
        self.refuse(HALF.replace("// tolerance", "// error: NonFinite\n// tolerance"), "Half: error must be one of")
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
