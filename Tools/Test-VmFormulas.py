#!/usr/bin/env python3
"""Tests Tools/Write-VmFormulas.py (#395): what it makes of an operation, and that a wrong description is refused by name."""
import importlib.util
import pathlib
import unittest

TOOL = pathlib.Path(__file__).resolve().parent / "Write-VmFormulas.py"
spec = importlib.util.spec_from_file_location("write_vm_formulas", TOOL)
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)

NUMBERS = {"Half": 7, "Step": 8, "Mix": 9, "Sum": 10, "Turn": 11, "Curve": 12, "Range": 13}
HALF = "// operation Half: node 1\n// tolerance: 0\nfloat LiberaFormulaHalf(float x) { return x * 0.5; }\n"
STEP = ("// operation Step: node 2\n// packet: edge, x\n// allowed: edge != 1.0e-3\n// tolerance: 4\n"
        "float LiberaFormulaStep(float x, float edge)\n{\n    return x > edge ? 1.0 : 0.0;\n}\n")
MIX = ("// operation Mix: node 3\n// packet: x, y, t = 0.5\n// shared: t\n// allowed: t >= 0.0\n// error: DivideByZero\n// terms: abs(x) + abs(y * t)\n"
       "// tolerance: 2\nfloat LiberaFormulaMix(float x, float y, float t) { return x + y * t; }\n")

SUM = ("// operation Sum: nodes 4, 5, 6\n// terms: dot(abs(v), v)\n// tolerance: 1\nfloat LiberaFormulaSum(float4 v) { return v.x + v.w; }\n")
TURN = "// operation Turn: node 7\n// result: finite\n// tolerance: 0\nfloat3 LiberaFormulaTurn(float3 a, float3 b) { return a; }\n"
CURVE = ("// operation Curve: node 8\n// precision: double\n// tolerance: 3\nfloat LiberaFormulaCurve(float x)\n{\n    float a = max(0.0, 1.5 * x);\n"
         "    return LiberaMathSin(x) + LiberaMathSin(a);\n}\n")
CHOICE = "// operation Choice: node 9\n// gpu: formula\n// tolerance: 0\nfloat LiberaFormulaChoice(float x, float edge) { return x < edge ? 0.0 : 1.0; }\n"
TANGENT = ("// operation Tangent: node 10\n// gpu: formula\n// precision: double\n// tolerance: 1\n"
           "float LiberaFormulaTangent(float x) { return 2.0 / LiberaMathTan(x); }\n")
ARC = "// operation Arc: node 11\n// gpu: none\n// precision: double\n// tolerance: 0\nfloat LiberaFormulaArc(float x) { return LiberaMathAtan(x); }\n"
RANGE = ("// operation Range: no node\n// packet: x, (low, high)\n// tolerance: 1\n"
         "float LiberaFormulaRange(float x, float low, float high) { return low + x * (high - low); }\n")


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
        self.assertIn('{"Step", 2, 8, 1, 1, {0, 0}, 2, 2, {1, 0}, {1, 1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, nullptr, 4, false},', cpu)
        self.assertIn("float LiberaGpuStep(float edge, float x)", gpu)
        self.assertIn("float value = LiberaFinite(edge) && LiberaFinite(x) && edge != 1.0e-3 ? LiberaFormulaStep(x, edge) : 0.0;", gpu)
        self.assertIn("return LiberaFinite(value) ? value : 0.0;", gpu)
        self.assertNotIn("0.5f", gpu)

    def test_an_operation_of_the_cpu_table(self):
        text = "// operation Half: table operation\n// rule: own\n// tolerance: 0\nfloat LiberaFormulaHalf(float x) { return x * 0.5; }\n"
        operations = tool.parse(text, NUMBERS)
        gpu = tool.render_gpu(operations)
        self.assertIn("float LiberaFormulaHalf(float x)", gpu)
        self.assertNotIn("LiberaGpuHalf", gpu)
        self.assertNotIn("Half", tool.render_graph(operations))
        self.assertIn("nullptr, 0, true},", tool.render_cpu(operations))
        self.refuse(text.replace("rule: own", "rule: other"), "rule can only be `own`")

    def test_an_input_that_the_gpu_does_not_have(self):
        operations = tool.parse(MIX, NUMBERS)
        cpu, gpu = tool.render_cpu(operations), tool.render_gpu(operations)
        self.assertIn('{"Mix", 3, 9, 1, 1, {0, 0}, 3, 2, {0, 1}, {1, 1}, 2, 0.5f, false, Result::DivideByZero, Mix::termsOf, 2, false},', cpu)
        self.assertIn("static constexpr bool kShared = true;", cpu)
        self.assertIn("static float terms(float x, float y, float t) noexcept { return abs(x) + abs(y * t); }", cpu)
        self.assertIn("float LiberaGpuMix(float x, float y)\n{\n    float t = 0.5;\n", gpu)

    def test_the_cpu_calculates_in_double(self):
        operations = tool.parse(CURVE, NUMBERS)
        cpu, gpu = tool.render_cpu(operations), tool.render_gpu(operations)
        self.assertIn("inline auto LiberaFormulaCurve(float x)\n{\n    double a = std::max(0.0, 1.5 * x);\n", cpu)
        self.assertIn("return math::deterministic::sin(x) + math::deterministic::sin(a);", cpu)
        self.assertIn("return LiberaRounded(LiberaFormulaCurve(inputs...));", cpu)
        self.assertIn("float LiberaFormulaCurve(float x)\n{\n    float a = max(0.0, 1.5 * x);\n    return LiberaMathSin(x) + LiberaMathSin(a);", gpu)
        self.refuse(CURVE.replace("double", "half"), "Curve: precision can only be `double`")

    def test_vectors(self):
        operations = tool.parse(SUM + "\n" + TURN, NUMBERS)
        cpu, gpu = tool.render_cpu(operations), tool.render_gpu(operations)
        self.assertIn('{"Sum", 6, 10, 4, 1, {4, 5}, 1, 1, {0}, {1}, kLbVmNoInput, 0.0f, false, Result::InvalidArgument, Sum::termsOf, 1, false},', cpu)
        self.assertIn('{"Turn", 7, 11, 3, 3, {0, 0}, 2, 2, {0, 1}, {1, 1}, kLbVmNoInput, 0.0f, true, Result::InvalidArgument, nullptr, 0, false},', cpu)
        self.assertIn("static float4 value(const float4& v) noexcept { return float4(LiberaFormulaSum(v), 0.0f, 0.0f, 0.0f); }", cpu)
        self.assertIn("return terms(float4(inputs[0], inputs[1], inputs[2], inputs[3]));", cpu)
        self.assertIn("float LiberaGpuSum(float4 v)", gpu)
        self.assertIn("return LiberaFinite(a) && LiberaFinite(b) ? LiberaFormulaTurn(a, b) : float3(0.0, 0.0, 0.0);", gpu)

    def test_the_table_of_the_nodes(self):
        table = tool.render_nodes(tool.parse(SUM + "\n" + TURN + "\n" + RANGE + "\n" + HALF.replace("node 1", "nodes 1, 2, 8, 9"), NUMBERS))
        self.assertIn("std::array<CustomNodeDescriptor, 8>", table)
        self.assertEqual([line.strip() for line in table.splitlines() if line.strip().startswith("descriptor<")],
                         ["descriptor<Half>(1),", "descriptor<Half, 2>(2),", "descriptor<Sum, 2>(4),", "descriptor<Sum, 3>(5),", "descriptor<Sum, 4>(6),",
                          "descriptor<Turn, 3>(7),", "descriptor<Half, 3>(8),", "descriptor<Half, 4>(9),"])
        self.assertIn('{"Half", 1, 7,', tool.render_cpu(tool.parse(HALF.replace("node 1", "nodes 1, 2, 8, 9"), NUMBERS)))
        self.refuse(HALF.replace("node 1", "nodes 1, 2"), "Half: a function of float has one node, or four")
        self.refuse(HALF.replace("node 1", "node 256"), "Half: the number of a node is 1 to 255")
        self.refuse(HALF.replace("node 1", "nodes 1, 2, 8, 9") + "\n" + SUM.replace("4, 5, 6", "4, 5, 9"), "two operations have the same node")

    def test_a_finite_result_is_not_looked_at_again(self):
        gpu = tool.render_gpu(tool.parse(HALF.replace("// tolerance", "// result: finite\n// tolerance"), NUMBERS))
        self.assertIn("return LiberaFinite(x) ? LiberaFormulaHalf(x) : 0.0;", gpu)

    def test_a_node_without_a_gpu_instruction(self):
        operations = tool.parse(CHOICE + "\n" + TANGENT + "\n" + ARC, NUMBERS)
        cpu, gpu, graph = tool.render_cpu(operations), tool.render_gpu(operations), tool.render_graph(operations)
        self.assertIn('{"Choice", 9, kLbVmNoInstruction, 1, 1,', cpu)
        self.assertIn('("Choice", ["x", "edge"], "select(lessthan(x, edge), 0.0, 1.0)",\n            [new(GpuOp.LessThan, 0, [0, 1]), new(GpuOp.Constant, 0.0, []), '
                      'new(GpuOp.Constant, 1.0, []), new(GpuOp.Select, 0, [2, 3, 4])]),', graph)
        self.assertIn('("Tangent", ["x"], "2.0 / (sin(x) / cos(x))",', graph)
        self.assertNotIn("Arc", graph)
        for name in ("Choice", "Tangent", "Arc"):
            self.assertNotIn(name, gpu)
        self.refuse(CHOICE.replace("// gpu: formula\n", ""), "Choice: no GPU instruction")
        self.refuse(CHOICE.replace("gpu: formula", "gpu: maybe"), "Choice: gpu must be")
        self.refuse(HALF.replace("// tolerance", "// gpu: none\n// tolerance"), "Half: the GPU has an instruction")
        self.refuse(TANGENT.replace("return", "float a = x; return"), "Tangent: .* one `return`")
        self.refuse(ARC.replace("gpu: none", "gpu: formula"), "Arc: the converter knows no GPU instructions for LiberaMathAtan")

    def test_an_operation_without_a_node(self):
        operations = tool.parse(RANGE, NUMBERS)
        cpu, gpu = tool.render_cpu(operations), tool.render_gpu(operations)
        self.assertIn('{"Range", 0, 13, 1, 1, {0, 0}, 3, 2, {0, 1}, {1, 2}, kLbVmNoInput,', cpu)
        self.assertIn("float LiberaGpuRange(float x, float2 lowToHigh)\n{\n    float low = lowToHigh.x;\n    float high = lowToHigh.y;\n", gpu)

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
        self.refuse(SUM.replace("nodes 4, 5, 6", "node 4"), "Sum: a function of float4 has three nodes")
        self.refuse(SUM.replace("// terms", "// allowed: true\n// terms"), "Sum: allowed is only for functions of float")
        self.refuse(TURN.replace("float3 b", "float b"), "Turn: parameter 'float b'")
        self.refuse(TURN.replace("float3 Libera", "float4 Libera"), "Turn: the result")
        self.refuse("float LiberaFormulaHalf(float x) { return x; }\n", "directly above")
        self.refuse("// operation Half: node 1\n", "no function follows")
        self.refuse(STEP.rstrip("}\n"), "Step: the function has no end")
        self.refuse("float other;\n", "only described functions")

    def refuse_plain(self, text, part):
        with self.assertRaisesRegex(tool.Problem, part):
            tool.parse_functions(text)

    def test_plain_functions(self):
        sample = (
            "// Contact helper.\n"
            "float4 LiberaConstraintSample(uint kind, bool inside, float3 p, float4 box, float scale)\n"
            "{\n"
            "    // keep 1.0 float in comment\n"
            "    float limit = 1.0e-6;\n"
            "    float3 d = p - box.xyz;\n"
            "    return inside ? float4(d * scale, limit) : float4(d, 0.0);\n"
            "}\n"
            "float LiberaConstraintOne(float x) { return x * 0.5; }\n"
        )
        functions = tool.parse_functions(sample)
        cpu = tool.render_constraint_cpu(functions)
        gpu = tool.render_constraint_gpu(functions)
        self.assertIn(
            "template <typename Real> LIBERAFX_CONSTRAINT_INLINE Float4<Real> LiberaConstraintSample("
            "uint kind, bool inside, const Float3<Real>& p, const Float4<Real>& box, Real scale) noexcept",
            cpu,
        )
        self.assertIn("// keep 1.0 float in comment", cpu)
        self.assertIn("Real limit = Real(1.0e-6);", cpu)
        self.assertIn("inline double abs(double v) noexcept { return std::fabs(v); }", cpu)
        self.assertIn("Float3<Real> d = p - box.xyz();", cpu)
        self.assertIn("return inside ? Float4<Real>(d * scale, limit) : Float4<Real>(d, Real(0.0));", cpu)
        self.assertIn("template <typename Real> LIBERAFX_CONSTRAINT_INLINE Real LiberaConstraintOne(Real x) noexcept { return x * Real(0.5); }", cpu)
        self.assertNotIn("LiberaGpu", gpu)
        self.assertIn("float4 LiberaConstraintSample(uint kind, bool inside, float3 p, float4 box, float scale)", gpu)
        self.assertIn("float limit = 1.0e-6;", gpu)

        self.refuse_plain("bool LiberaConstraintFlag(float x) { return x > 0.0; }\n", "result 'bool' is not float, float3 or float4")
        self.refuse_plain("float LiberaConstraintEmpty() { return 0.0; }\n", "expected at least one parameter")
        self.refuse_plain("float LiberaConstraintBadParam(float2 x) { return x.x; }\n", "parameter 'float2 x' is not")
        self.refuse_plain("float LiberaConstraintInout(inout float x) { return x; }\n", "parameter 'inout float x' is not")
        self.refuse_plain("float LiberaConstraintDupParam(float x, float x) { return x; }\n", "duplicate parameter x")
        self.refuse_plain("float LiberaConstraintOne(float x) { return x; }\nfloat LiberaConstraintOne(float x) { return x; }\n", "same name")
        self.refuse_plain("float LiberaConstraintOpen(float x)\n{\n    return x;\n", "has no end")
        self.refuse_plain("float stray = 1.0;\n", "only functions may stand here")
        self.refuse_plain("// operation Half: node 1\nfloat LiberaConstraintOne(float x) { return x; }\n", "no `// operation` description")

    def test_the_checked_in_files_are_current(self):
        operations = tool.parse(tool.SOURCE.read_text(encoding="utf-8"), tool.gpu_numbers())
        functions = tool.parse_functions(tool.CONSTRAINT_SOURCE.read_text(encoding="utf-8"))
        for target, content in (*tool.targets(operations), *tool.constraint_targets(functions)):
            self.assertEqual(target.read_text(encoding="utf-8"), content, f"{target.name} is old: run python Tools/Write-VmFormulas.py")


if __name__ == "__main__":
    unittest.main()
