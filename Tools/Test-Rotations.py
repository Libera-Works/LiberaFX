#!/usr/bin/env python3
"""Tests Tools/Write-Rotations.py (#562): what it makes of a function, and that other text is refused."""
import importlib.util
import pathlib
import unittest

TOOL = pathlib.Path(__file__).resolve().parent / "Write-Rotations.py"
spec = importlib.util.spec_from_file_location("write_rotations", TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)


def function(*lines: str, head: str = "float LiberaRotationOne(float3 v, float t)") -> str:
    return "\n".join([head, "{", *(f"    {line}" for line in lines), "}", ""])


class Rotations(unittest.TestCase):
    def test_instructions(self):
        made = tool.render_gpu(tool.parse(function("float a = v.y * 2.0;", "return a > t ? a : -t;")))
        steps = [line.strip() for line in made.splitlines() if line.startswith("            ")]
        self.assertEqual(steps, [
            "new(GpuOp.Component, GpuType.Float, [0], Lane: 1),", "new(GpuOp.Constant, GpuType.Float, [], Value: [2.0]),", "new(GpuOp.Mul, GpuType.Float, [2, 3]),",
            "new(GpuOp.GreaterThan, GpuType.Bool, [4, 1]),", "new(GpuOp.Constant, GpuType.Float, [], Value: [0.0]),", "new(GpuOp.Sub, GpuType.Float, [6, 1]),",
            "new(GpuOp.Select, GpuType.Float, [5, 4, 7]),"])
        self.assertIn("], 8),", made)

    def test_calls_and_vectors(self):
        two = function("return LiberaRotationOne(v * t, t);", head="float LiberaRotationTwo(float3 v, float t)")
        made = tool.render_gpu(tool.parse(function("return dot(v, v) * t;") + two))
        self.assertIn("new(GpuOp.Compose, GpuType.Float3, [1, 1, 1])", made)  # a number times a vector
        self.assertEqual(made.count("GpuOp.Dot"), 2)  # its own, and inside the one that calls it

    def test_cpp(self):
        made = tool.render_cpu(tool.parse(function("float3 a = float3(t, 0.5, v.z);", "return a.x;")))
        self.assertIn("template <typename Real> inline Real LiberaRotationOne(Real3<Real> v, Real t) noexcept", made)
        self.assertIn("    Real3<Real> a = Real3<Real>(t, Real(0.5), v.z);", made)

    def test_refused(self):
        for text in (function("t = 2.0;", "return t;"), function("float a = t;"), function("return sin(t);"), function("return v;"), function("return LiberaRotationOne(v, t);"),
                     function("return v.x + v * t;"), "float x;\n"):
            with self.subTest(text=text), self.assertRaises(tool.Problem):
                tool.render_gpu(tool.parse(text))

    def test_files_are_new(self):
        functions = tool.parse(tool.SOURCE.read_text(encoding="utf-8"))
        for target, content in ((tool.CPU_TARGET, tool.render_cpu(functions)), (tool.GPU_TARGET, tool.render_gpu(functions))):
            self.assertEqual(target.read_text(encoding="utf-8"), content, f"{target.name} is old: run python Tools/Write-Rotations.py")


if __name__ == "__main__":
    unittest.main()
