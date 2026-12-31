#!/usr/bin/env python3
"""Write the CPU's and the GPU's form of the VM operations from their one source, Core/Shared/Vm/Formulas.lsl (#395):
Core/Source/Vm/LbVmFormulas.generated.h, the table of the CPU's nodes in Core/Source/Vm/LbVmFormulaNodes.generated.h (#629),
Core/Shared/Shaders/GpuShared/VmFormulas.generated.lsl and, for the nodes that the
converter makes of several GPU instructions, Converter/Gpu/VmFormulas.generated.cs. Also writes the constraint solver's
shared formulas from Core/Shared/Vm/ConstraintFormulas.lsl to Core/Source/Constraints/LbConstraintFormulas.generated.h
and Core/Shared/Shaders/GpuShared/ConstraintFormulas.generated.lsl.

The source says how an operation is described. Run this after editing either file; --check writes nothing and fails
when a generated file is old (ctest liberafx_vm_formulas_generated and the tool tests run it).
"""
import ast
import pathlib
import re
import sys

from liberatools import vm_catalogue

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Core" / "Shared" / "Vm" / "Formulas.lsl"
CPU_TARGET = ROOT / "Core" / "Source" / "Vm" / "LbVmFormulas.generated.h"
NODES_TARGET = ROOT / "Core" / "Source" / "Vm" / "LbVmFormulaNodes.generated.h"
GPU_TARGET = ROOT / "Core" / "Shared" / "Shaders" / "GpuShared" / "VmFormulas.generated.lsl"
GRAPH_TARGET = ROOT / "Converter" / "Gpu" / "VmFormulas.generated.cs"
CONSTRAINT_SOURCE = ROOT / "Core" / "Shared" / "Vm" / "ConstraintFormulas.lsl"
CONSTRAINT_CPU_TARGET = ROOT / "Core" / "Source" / "Constraints" / "LbConstraintFormulas.generated.h"
CONSTRAINT_GPU_TARGET = ROOT / "Core" / "Shared" / "Shaders" / "GpuShared" / "ConstraintFormulas.generated.lsl"
OPERATIONS = ROOT / "Editor" / "Assets" / "Vm" / "Operations.json"
NOTE = "// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT."
CONSTRAINT_NOTE = "// Generated from Core/Shared/Vm/ConstraintFormulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT."
MAX_INPUTS = 5
ERRORS = ("InvalidArgument", "DivideByZero", "NonFinite")

OPERATION = re.compile(r"^// operation (\w+): (?:(no node|table operation)|nodes? (\d+(?:, \d+)*))$")
FIELD = re.compile(r"^// (gpu|rule|packet|shared|precision|allowed|error|result|terms|tolerance): (.+)$")
FUNCTION = re.compile(r"^(float[34]?) LiberaFormula(\w+)\(([^)]*)\)")
PLAIN_FUNCTION = re.compile(r"^(\w+) (\w+)\(([^)]*)\)")
LANES = {"float": 1, "float3": 3, "float4": 4}
PLAIN_TYPES = {"float": "Real", "float3": "const Float3<Real>&", "float4": "const Float4<Real>&", "bool": "bool", "uint": "uint"}
PLAIN_RESULTS = {"float": "Real", "float3": "Float3<Real>", "float4": "Float4<Real>"}
FLOAT = re.compile(r"(?<![\w.])(\d+(?:\.\d+)?e[-+]?\d+|\d+\.\d+)(?![\w.])")
SWIZZLE = re.compile(r"\.([xyzw][xyzw]+)(?![A-Za-z0-9_(])")
# The functions of LiberaMath.lsl and of the shader language in the converter's formula language (GpuDsl.cs); {0} is the input.
GRAPH_SIGNS = {ast.Add: "Add", ast.Sub: "Sub", ast.Mult: "Mul", ast.Div: "Div"}
GRAPH_FUNCTIONS = {"floor": "Floor", "ceil": "Ceil", "sin": "Sin", "cos": "Cos", "pow": "Pow", "log": "Log", "select": "Select",
                   "lessthan": "LessThan", "greaterthan": "GreaterThan"}
GRAPH_CALLS = {"floor": "floor({0})", "trunc": "select(greaterthan({0}, 0.0), floor({0}), ceil({0}))", "LiberaMathTan": "(sin({0}) / cos({0}))",
               "LiberaMathExp2": "pow(2.0, {0})", "LiberaMathLog10": "(log({0}) * 0.4342944819032518)"}
CALL = re.compile(r"\b(\w+)\((\w+)\)")
CHOICE = re.compile(r"(\w+) < (\w+) \? ([^?:]+) : ([^?:]+)")


class Problem(Exception):
    pass


def parse(text: str, gpu_numbers: dict[str, int]) -> list[dict]:
    """The operations of the source, in its order."""
    lines = text.splitlines()
    operations, current, index = [], None, 0
    while index < len(lines):
        line = lines[index]
        if match := OPERATION.match(line):
            if current:
                raise Problem(f"{current['name']}: no function follows its description")
            current = {"name": match[1], "nodes": [int(node) for node in (match[3] or "0").split(", ")], "table": match[2] == "table operation"}
        elif current is not None and (match := FIELD.match(line)):
            if match[1] in current:
                raise Problem(f"{current['name']}: {match[1]} is given twice")
            current[match[1]] = match[2].strip()
        elif match := FUNCTION.match(line):
            if current is None or match[2] != current["name"]:
                raise Problem(f"line {index + 1}: LiberaFormula{match[2]} has no `// operation {match[2]}: node N` directly above it")
            body = [line]
            while body[-1] != "}" and not (len(body) == 1 and line.endswith("}")):
                index += 1
                if index == len(lines):
                    raise Problem(f"{current['name']}: the function has no end (a line with only a closing brace)")
                body.append(lines[index])
            current["body"] = body
            operations.append(finish(current, match[1], match[3], gpu_numbers))
            current = None
        elif line.strip() and not line.startswith("//"):
            raise Problem(f"line {index + 1}: only described functions may stand here: {line.strip()}")
        index += 1
    if current:
        raise Problem(f"{current['name']}: no function follows its description")
    names = [operation["name"] for operation in operations]
    nodes = [node for operation in operations for node, _ in operation["table nodes"]]
    for key, values in (("name", names), ("node", nodes)):
        if len(set(values)) != len(values):
            raise Problem(f"two operations have the same {key}")
    return operations


def finish(operation: dict, result: str, parameters: str, gpu_numbers: dict[str, int]) -> dict:
    name = operation["name"]
    inputs = []
    vector = parameters.partition(" ")[0]
    if vector not in LANES:
        raise Problem(f"{name}: parameter {parameters.split(',')[0]!r} is not `float NAME`, `float3 NAME` or `float4 NAME`")
    for parameter in parameters.split(","):
        kind, _, parameter_name = parameter.strip().partition(" ")
        if kind != vector or not parameter_name.isidentifier():
            raise Problem(f"{name}: parameter {parameter.strip()!r} is not `{vector} NAME`")
        inputs.append(parameter_name)
    if len(inputs) > MAX_INPUTS:
        raise Problem(f"{name}: at most {MAX_INPUTS} inputs")
    lanes = LANES[vector]
    if result not in ("float", vector):
        raise Problem(f"{name}: the result can only be a float or {vector}")
    nodes = operation["nodes"]
    if len(nodes) not in {1: (1, 4), 3: (1,), 4: (3,)}[lanes]:
        raise Problem(f"{name}: a function of {vector} has {({1: 'one node, or four for 1, 2, 3 and 4 lanes', 3: 'one node', 4: 'three nodes, for 2, 3 and 4 lanes'})[lanes]}")
    if any(node > 255 or node == 0 and len(nodes) > 1 for node in nodes):
        raise Problem(f"{name}: the number of a node is 1 to 255")
    table = [] if nodes == [0] else list(zip(nodes, {1: (1, 2, 3, 4), 3: (3,), 4: (2, 3, 4)}[lanes]))
    if lanes == 1:
        operation = operation | {"nodes": nodes[:1]}  # the recorded reference looks at one lane
    if lanes > 1 and (others := [key for key in ("packet", "shared", "allowed") if key in operation]):
        raise Problem(f"{name}: {others[0]} is only for functions of float")
    packet, fixed, operands = [], {}, []
    for item in filter(str.strip, re.findall(r"\([^)]*\)|[^,()]+", operation.get("packet", ", ".join(inputs)))):
        if pair := re.fullmatch(r"\((\w+), (\w+)\)", item.strip()):
            operands.append(pair.groups())
            packet += pair.groups()
            continue
        parameter_name, equals, number = (part.strip() for part in item.partition("="))
        if not equals:
            operands.append((parameter_name,))
        if equals:
            if not FLOAT.fullmatch(number):
                raise Problem(f"{name}: packet: {number!r} is not a number like 1.0")
            fixed[parameter_name] = number
        else:
            packet.append(parameter_name)
    if sorted([*packet, *fixed]) != sorted(inputs) or len(fixed) > 1:
        raise Problem(f"{name}: packet names {[*packet, *fixed]}, the function has {inputs}")
    if operation.get("shared", inputs[-1]) != inputs[-1]:
        raise Problem(f"{name}: shared must be the last parameter")
    if operation.get("error", ERRORS[0]) not in ERRORS or "error" in operation and "allowed" not in operation:
        raise Problem(f"{name}: error must be one of {', '.join(ERRORS)}, for inputs that `allowed` leaves out")
    if operation.get("result", "finite") != "finite":
        raise Problem(f"{name}: result can only be `finite`")
    if operation.get("precision", "double") != "double" or "precision" in operation and lanes > 1:
        raise Problem(f"{name}: precision can only be `double`, for functions of float")
    if not operation.get("tolerance", "").isdigit():
        raise Problem(f"{name}: tolerance must be a whole number of float steps")
    if operation.get("gpu", "formula") not in ("formula", "none"):
        raise Problem(f"{name}: gpu must be `formula` or `none`")
    if ("gpu" in operation) == (name in gpu_numbers):
        raise Problem(f"{name}: " + ("the GPU has an instruction of that name, so there is no `gpu:`" if name in gpu_numbers else
                      f"no GPU instruction of that name in {OPERATIONS.name}; say `gpu: formula` or `gpu: none`"))
    if "gpu" in operation and "packet" in operation:
        raise Problem(f"{name}: packet is only for a GPU instruction")
    if operation.get("rule", "own") != "own" or "rule" in operation and ("gpu" in operation or "packet" in operation):
        raise Problem(f"{name}: rule can only be `own`, for a GPU instruction with the function's own inputs")
    graph = None
    if operation.get("gpu") == "formula" or fixed or operation["nodes"] == [0] and not operation["table"]:
        graph = graph_text(name, operation["body"], inputs)
    return operation | {"table nodes": table, "type": vector, "lanes": lanes, "resultLanes": LANES[result], "inputs": inputs, "packet": packet, "fixed": fixed, "operands": operands, "graph": graph, "gpu": gpu_numbers.get(name), "tolerance": int(operation["tolerance"])}


def graph_text(name: str, body: list[str], inputs: list[str]) -> str:
    """The function, which has to be one expression, in the converter's formula language."""
    match = re.fullmatch(r"[^{]*\{ return (.+); \}", " ".join(line.strip() for line in body))
    if not match:
        raise Problem(f"{name}: a function that the converter makes of GPU instructions is one `return`")
    text = CHOICE.sub(r"select(lessthan(\1, \2), \3, \4)", match[1])

    def call(found: re.Match) -> str:
        if found[1] not in GRAPH_CALLS:
            raise Problem(f"{name}: the converter knows no GPU instructions for {found[1]}")
        return GRAPH_CALLS[found[1]].format(found[2])
    text = text if text != match[1] else CALL.sub(call, text)
    if left := re.search(r"[^\w\s.,()*/+-]", text):
        raise Problem(f"{name}: {left[0]!r} is not in the converter's formula language")
    return text


def graph_steps(name: str, text: str, inputs: list[str]) -> list[str]:
    """That text as the converter's instructions, each after the ones that it reads: the inputs are 0, 1, ..., then come the steps."""
    steps = []

    def number_of(node: ast.AST) -> int:
        if isinstance(node, ast.Name) and node.id in inputs:
            return inputs.index(node.id)
        if isinstance(node, ast.Constant):
            step = f"new(GpuOp.Constant, {node.value!r}, [])"
        elif isinstance(node, ast.BinOp) and type(node.op) in GRAPH_SIGNS:
            step = f"new(GpuOp.{GRAPH_SIGNS[type(node.op)]}, 0, [{number_of(node.left)}, {number_of(node.right)}])"
        elif isinstance(node, ast.Call) and node.func.id in GRAPH_FUNCTIONS:
            step = f"new(GpuOp.{GRAPH_FUNCTIONS[node.func.id]}, 0, [{', '.join(str(number_of(argument)) for argument in node.args)}])"
        else:
            raise Problem(f"{name}: the converter knows no GPU instruction for {ast.unparse(node)!r}")
        steps.append(step)
        return len(inputs) + len(steps) - 1
    number_of(ast.parse(text, mode="eval").body)
    return steps


def cpp(text: str) -> str:
    return FLOAT.sub(r"\1f", text).replace("LIBERA_LOOP ", "")


def own_functions(text: str) -> str:
    return re.sub(r"\bLiberaMath(\w)(\w*)\(", lambda match: f"math::deterministic::{match[1].lower()}{match[2]}(", text)


def cpu_body(operation: dict) -> list[str]:
    """The function in C++. With `precision: double` its numbers are double and its LiberaMath functions Core's own; the parameters stay float,
    so that a function of a parameter is the one that Core has for float, which is rounded already."""
    if "precision" not in operation:
        return ["inline " + cpp(operation["body"][0]), *map(cpp, operation["body"][1:])]
    head, brace, rest = operation["body"][0].partition(")")
    text = "\n".join([rest, *operation["body"][1:]])
    text = re.sub(r"\bfloat\b", "double", text)
    text = re.sub(r"\b(max|sqrt|clamp)\(", r"std::\1(", text)
    text = own_functions(text)
    return (head.replace("float", "inline auto", 1) + brace + text).split("\n")


def signature(operation: dict, expression: str) -> str:
    """The parameters of a C++ function that gives the expression; the ones it does not use have no name."""
    kind = "float" if operation["lanes"] == 1 else f"const {operation['type']}&"
    return ", ".join(f"{kind} {name}" if re.search(rf"\b{name}\b", expression) else kind for name in operation["inputs"])


def cpu_value(operation: dict) -> list[str]:
    """How LbVmFormulaNode.h calls the function: with floats, or with float4 for every vector."""
    name, lanes = operation["name"], operation["lanes"]
    if lanes == 1:
        value = f"LiberaFormula{name}(inputs...)"
        if "precision" in operation:
            value = f"LiberaRounded({value})"
        return [f"    template <typename... Inputs> static float value(Inputs... inputs) noexcept {{ return {value}; }}"]
    parameters = ", ".join(f"const float4& {item}" for item in operation["inputs"])
    arguments = ", ".join(item if lanes == 4 else f"float3({item}.x, {item}.y, {item}.z)" for item in operation["inputs"])
    result = f"LiberaFormula{name}({arguments})" + {1: ", 0.0f, 0.0f, 0.0f", 3: ", 0.0f", 4: ""}[operation["resultLanes"]]
    return [f"    static constexpr unsigned kResultLanes = {operation['resultLanes']};",
            f"    static float4 value({parameters}) noexcept {{ return float4({result}); }}"]


def render_cpu(operations: list[dict]) -> str:
    lines = [NOTE, "// The CPU VM's nodes and batch loops call these; an input that is not allowed gives 0, and they tell it.", "#pragma once", "",
             '#include "../Math/LbFloatPolicy.h"', '#include "../Math/LbDeterministicMath.h"', '#include "../Gpu/LbLslCpp.h"', '#include "liberafx/engine/Host/LbRuntimeResult.h"', "",
             "#include <algorithm>", "#include <cmath>", "#include <cstdint>", "",
             "namespace liberafx::vm_formula", "{", "using gpu_reference::abs;", "using gpu_reference::asfloat;", "using gpu_reference::asuint;", "using gpu_reference::ceil;", "using gpu_reference::floor;",
             "using gpu_reference::float3;", "using gpu_reference::float4;", "using gpu_reference::max;", "using gpu_reference::sqrt;",
             "using gpu_reference::trunc;", "using gpu_reference::uint;", "",
             "// Bits rather than std::isfinite: some MSVC toolsets call out for each element.",
             "inline bool LiberaFinite(float x) noexcept { return (gpu_reference::asuint(x) & 0x7f800000u) != 0x7f800000u; }",
             "inline float LiberaRounded(float x) noexcept { return x; }",
             "inline float LiberaRounded(double x) noexcept { return math::deterministic::toFloat(x); }"]
    for operation in operations:
        allowed = cpp(operation.get("allowed", "true"))
        lanes = operation["lanes"]
        numbers = [", ".join(f"inputs[{index * lanes + lane}]" for lane in range(lanes)) for index in range(len(operation["inputs"]))]
        numbers = ", ".join(numbers if lanes == 1 else [f"{operation['type']}({item})" for item in numbers])
        lines += ["", *cpu_body(operation),
                  f"struct {operation['name']} final", "{", f"    static constexpr unsigned kInputs = {len(operation['inputs'])};",
                  f"    static constexpr bool kLimited = {'true' if 'allowed' in operation else 'false'};",
                  f"    static constexpr bool kFinite = {'true' if 'result' in operation else 'false'};",
                  f"    static constexpr bool kVector = {'true' if lanes > 1 else 'false'};",
                  f"    static constexpr bool kShared = {'true' if 'shared' in operation else 'false'};",
                  f"    static constexpr Result kError = Result::{operation.get('error', ERRORS[0])};",
                  *([f"    static bool allowed({signature(operation, allowed)}) noexcept {{ return {allowed}; }}"] if lanes == 1 else []),
                  *cpu_value(operation)]
        if "terms" in operation:
            terms = own_functions(cpp(operation["terms"]))
            lines += [f"    static float terms({signature(operation, terms)}) noexcept {{ return {terms}; }}",
                      f"    static float termsOf(const float* inputs) noexcept {{ return terms({numbers}); }}"]
        lines.append("};")
    lines += ["", "// For the recorded reference (Core/tests/Vm/FormulaTests.cpp). packet: which input each GPU operand is. fixedInput: the input",
              "// that has no operand (kLbVmNoInput: none), and the number that the GPU takes for it. terms: what gpuTolerance is measured",
              "// against, if not the result.",
              "inline constexpr std::uint8_t kLbVmNoInput = 255;", "inline constexpr std::uint16_t kLbVmNoInstruction = 65535;",
              "struct LbVmFormulaInfo final", "{", "    const char* name;", "    std::uint8_t node; // 0: none, only the GPU has the operation", "    std::uint16_t gpuInstruction; // kLbVmNoInstruction: none",
              "    std::uint8_t lanes; // of an input: 1, or the whole vector that the node takes", "    std::uint8_t resultLanes;",
              "    std::uint8_t narrow[2]; // the nodes for 2 and 3 lanes, else 0",
              "    std::uint8_t inputCount;", "    std::uint8_t operandCount;",
              f"    std::uint8_t packet[{MAX_INPUTS}];", "    std::uint8_t inputsPerOperand[4]; // 2: the input and the next one are the operand's x and y", "    std::uint8_t fixedInput;", "    float fixedValue;", "    bool finite;", "    Result error;",
              "    float (*terms)(const float* inputs) noexcept;", "    std::uint32_t gpuTolerance;", "    bool ownRule; // the GPU does not give 0 for each error of the CPU", "};",
              f"inline constexpr LbVmFormulaInfo kLbVmFormulas[{len(operations)}] = {{"]
    for operation in operations:
        order = [str(operation["inputs"].index(names[0])) for names in operation["operands"]]
        fixed = [(str(operation["inputs"].index(name)), cpp(number)) for name, number in operation["fixed"].items()] or [("kLbVmNoInput", "0.0f")]
        lines.append(f'    {{"{operation["name"]}", {operation["nodes"][-1]}, {"kLbVmNoInstruction" if operation["gpu"] is None else operation["gpu"]}, {operation["lanes"]}, {operation["resultLanes"]}, '
                     f'{{{", ".join(map(str, operation["nodes"][:-1] or [0, 0]))}}}, {len(operation["inputs"])}, {len(order)}, {{{", ".join(order)}}}, {{{", ".join(str(len(names)) for names in operation["operands"][:4])}}}, '
                     f'{fixed[0][0]}, {fixed[0][1]}, {"true" if "result" in operation else "false"}, '
                     f'Result::{operation.get("error", ERRORS[0])}, {operation["name"] + "::termsOf" if "terms" in operation else "nullptr"}, {operation["tolerance"]}, {"true" if "rule" in operation else "false"}}},')
    return "\n".join(lines + ["};", "} // namespace liberafx::vm_formula", ""])


def render_nodes(operations: list[dict]) -> str:
    """The nodes that are a formula, by their number. A width of 1 is the template's own."""
    nodes = sorted((node, width, operation["name"]) for operation in operations for node, width in operation["table nodes"])
    return "\n".join([NOTE, "// The nodes of the CPU VM that are a formula, in the order of their numbers. LbBuiltinNodes.cpp puts them with the others.", "#pragma once", "",
                      '#include "LbVmFormulaNode.h"', "", "#include <array>", "", "namespace liberafx::vm_formula", "{",
                      f"inline auto formulaNodes() noexcept -> std::array<CustomNodeDescriptor, {len(nodes)}>", "{", "    return {",
                      *(f"        descriptor<{name}{f', {width}' if width > 1 else ''}>({node})," for node, width, name in nodes),
                      "    };", "}", "} // namespace liberafx::vm_formula", ""])


def render_gpu(operations: list[dict]) -> str:
    lines = [NOTE, "// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed and for a result that is not finite.",
             "// Portable Libera shader source: see docs/design/shader-sdk.md.", "",
             "bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }",
             "bool LiberaFinite(float3 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z); }",
             "bool LiberaFinite(float4 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z) && LiberaFinite(v.w); }"]
    for operation in operations:
        if "gpu" not in operation or operation["gpu"] is None:
            continue
        if "rule" in operation:
            lines += ["", *operation["body"]]
            continue
        allowed = [f"LiberaFinite({name})" for name in operation["packet"]]
        if "allowed" in operation:
            allowed.append(operation["allowed"])
        parameters = ", ".join(f"{operation['type']} {names[0]}" if len(names) == 1 else f"float2 {names[0]}To{names[1][0].upper()}{names[1][1:]}"
                               for names in operation["operands"])
        pairs = [f"    float {name} = {names[0]}To{names[1][0].upper()}{names[1][1:]}.{lane};" for names in operation["operands"] if len(names) == 2
                 for name, lane in zip(names, "xy")]
        result = "float" if operation["resultLanes"] == 1 else operation["type"]
        zero = {1: "0.0", 3: "float3(0.0, 0.0, 0.0)", 4: "float4(0.0, 0.0, 0.0, 0.0)"}[operation["resultLanes"]]
        value = f"{' && '.join(allowed)} ? LiberaFormula{operation['name']}({', '.join(operation['inputs'])}) : {zero};"
        lines += ["", *operation["body"], f"{result} LiberaGpu{operation['name']}({parameters})", "{",
                  *pairs, *(f"    float {name} = {number};" for name, number in operation["fixed"].items())]
        lines += [f"    return {value}", "}"] if "result" in operation else [f"    {result} value = {value}", f"    return LiberaFinite(value) ? value : {zero};", "}"]
    return "\n".join(lines + [""])


def render_graph(operations: list[dict]) -> str:
    lines = [NOTE, "namespace LiberaFx.Converter.Gpu;", "", "public static partial class VmFormulas", "{",
             "    private static (string Name, string[] Inputs, string Text, Step[] Steps)[] Formulas =>", "    ["]
    for operation in operations:
        if operation["graph"]:
            inputs = ", ".join(f'"{name}"' for name in operation["inputs"])
            steps = ", ".join(graph_steps(operation["name"], operation["graph"], operation["inputs"]))
            lines += [f'        ("{operation["name"]}", [{inputs}], "{operation["graph"]}",', f"            [{steps}]),"]
    return "\n".join(lines + ["    ];", "}", ""])


def targets(operations: list[dict]) -> tuple:
    return (CPU_TARGET, render_cpu(operations)), (NODES_TARGET, render_nodes(operations)), (GPU_TARGET, render_gpu(operations)), (GRAPH_TARGET, render_graph(operations))


def parse_functions(text: str) -> list[dict]:
    """Plain functions without node, instruction or error rule (ConstraintFormulas.lsl)."""
    lines = text.splitlines()
    functions, index = [], 0
    while index < len(lines):
        line = lines[index]
        if OPERATION.match(line):
            raise Problem(f"line {index + 1}: plain functions have no `// operation` description")
        if match := PLAIN_FUNCTION.match(line):
            rest = line[match.end():].strip()
            if rest and not rest.startswith("{"):
                raise Problem(f"line {index + 1}: only functions may stand here: {line.strip()}")
            result, name, raw_params = match[1], match[2], match[3]
            if result not in PLAIN_RESULTS:
                raise Problem(f"{name}: result {result!r} is not float, float3 or float4")
            if not raw_params.strip():
                raise Problem(f"{name}: expected at least one parameter")
            parameters, seen = [], set()
            for parameter in raw_params.split(","):
                kind, _, parameter_name = parameter.strip().partition(" ")
                if kind not in PLAIN_TYPES or not parameter_name.isidentifier():
                    raise Problem(f"{name}: parameter {parameter.strip()!r} is not float, float3, float4, bool or uint NAME")
                if parameter_name in seen:
                    raise Problem(f"{name}: duplicate parameter {parameter_name}")
                seen.add(parameter_name)
                parameters.append((kind, parameter_name))
            body = [line]
            while body[-1] != "}" and not (len(body) == 1 and line.endswith("}")):
                index += 1
                if index == len(lines):
                    raise Problem(f"{name}: the function has no end (a line with only a closing brace)")
                body.append(lines[index])
            functions.append({"name": name, "result": result, "parameters": parameters, "body": body})
        elif line.strip() and not line.startswith("//"):
            raise Problem(f"line {index + 1}: only functions may stand here: {line.strip()}")
        index += 1
    names = [function["name"] for function in functions]
    if len(set(names)) != len(names):
        raise Problem("two functions have the same name")
    return functions


def template_cpp(line: str) -> str:
    code, sep, comment = line.partition("//")
    code = SWIZZLE.sub(r".\1()", code)
    code = FLOAT.sub(r"Real(\1)", code)
    code = re.sub(r"\bfloat3\b", "Float3<Real>", code)
    code = re.sub(r"\bfloat4\b", "Float4<Real>", code)
    code = re.sub(r"\bfloat\b", "Real", code)
    return code + sep + comment


def render_constraint_cpu(functions: list[dict]) -> str:
    lines = [CONSTRAINT_NOTE, "#pragma once", "",
             '#include "../Math/LbFloatPolicy.h"', '#include "../Gpu/LbLslCpp.h"', "",
             "#include <cmath>", "#include <cstdint>", "",
             "// Always inlined: as calls, the vectors go through memory and a contact takes up to twice as long.",
             "#if defined(_MSC_VER)", "#define LIBERAFX_CONSTRAINT_INLINE __forceinline", "#else",
             "#define LIBERAFX_CONSTRAINT_INLINE inline __attribute__((always_inline))", "#endif", "",
             "namespace liberafx::constraint_formula", "{",
             "using gpu_reference::abs;", "using gpu_reference::ceil;", "using gpu_reference::clamp;",
             "using gpu_reference::cross;", "using gpu_reference::dot;", "using gpu_reference::Float2;",
             "using gpu_reference::Float3;", "using gpu_reference::Float4;", "using gpu_reference::floor;",
             "using gpu_reference::fmod;", "using gpu_reference::isfinite;", "using gpu_reference::length;",
             "using gpu_reference::lerp;", "using gpu_reference::max;", "using gpu_reference::min;",
             "using gpu_reference::normalize;", "using gpu_reference::round;", "using gpu_reference::rsqrt;",
             "using gpu_reference::saturate;", "using gpu_reference::sqrt;", "using gpu_reference::trunc;",
             "using gpu_reference::uint;", "",
             "inline double abs(double v) noexcept { return std::fabs(v); }",
             "inline double floor(double v) noexcept { return std::floor(v); }",
             "inline double ceil(double v) noexcept { return std::ceil(v); }",
             "inline double trunc(double v) noexcept { return std::trunc(v); }",
             "inline double sqrt(double v) noexcept { return std::sqrt(v); }",
             "inline double rsqrt(double v) noexcept { return 1.0 / std::sqrt(v); }",
             "inline double fmod(double a, double b) noexcept { return std::fmod(a, b); }",
             "inline double min(double a, double b) noexcept { return a < b ? a : b; }",
             "inline double max(double a, double b) noexcept { return a > b ? a : b; }",
             "inline double clamp(double v, double lo, double hi) noexcept { return min(max(v, lo), hi); }",
             "inline double round(double v) noexcept { return std::nearbyint(v); }",
             "inline double lerp(double a, double b, double t) noexcept { return a + (b - a) * t; }",
             "inline bool isfinite(double v) noexcept { return std::isfinite(v); }",
             "inline double saturate(double v) noexcept { return clamp(v, 0.0, 1.0); }"]
    for function in functions:
        params = ", ".join(f"{PLAIN_TYPES[kind]} {name}" for kind, name in function["parameters"])
        header = f"template <typename Real> LIBERAFX_CONSTRAINT_INLINE {PLAIN_RESULTS[function['result']]} {function['name']}({params}) noexcept"
        body = function["body"]
        if len(body) == 1:
            _, _, rest = body[0].partition(")")
            lines += ["", header + template_cpp(rest)]
        else:
            lines += ["", header, *(template_cpp(line) for line in body[1:])]
    return "\n".join(lines + ["} // namespace liberafx::constraint_formula", "", "#undef LIBERAFX_CONSTRAINT_INLINE", ""])


def render_constraint_gpu(functions: list[dict]) -> str:
    lines = [CONSTRAINT_NOTE, "// Portable Libera shader source: see docs/design/shader-sdk.md."]
    for function in functions:
        lines += ["", *function["body"]]
    return "\n".join(lines + [""])


def constraint_targets(functions: list[dict]) -> tuple:
    return (CONSTRAINT_CPU_TARGET, render_constraint_cpu(functions)), (CONSTRAINT_GPU_TARGET, render_constraint_gpu(functions))


def gpu_numbers() -> dict[str, int]:
    return {entry["id"]: entry["op"] for entry in vm_catalogue.load(OPERATIONS).gpu}


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-VmFormulas.py", "Tools/liberatools/vm_catalogue.py", *(path.relative_to(ROOT).as_posix() for path in (
        SOURCE, OPERATIONS, CPU_TARGET, NODES_TARGET, GPU_TARGET, GRAPH_TARGET, CONSTRAINT_SOURCE, CONSTRAINT_CPU_TARGET, CONSTRAINT_GPU_TARGET))]


def main() -> int:
    try:
        operations = parse(SOURCE.read_text(encoding="utf-8"), gpu_numbers())
    except Problem as problem:
        print(f"{SOURCE}: {problem}", file=sys.stderr)
        return 1
    try:
        functions = parse_functions(CONSTRAINT_SOURCE.read_text(encoding="utf-8"))
    except Problem as problem:
        print(f"{CONSTRAINT_SOURCE}: {problem}", file=sys.stderr)
        return 1
    old = False
    for target, content in (*targets(operations), *constraint_targets(functions)):
        if "--check" not in sys.argv:
            target.write_text(content, encoding="utf-8", newline="\n")
        elif not target.exists() or target.read_text(encoding="utf-8") != content:
            print(f"{target} is old: run python Tools/Write-VmFormulas.py", file=sys.stderr)
            old = True
    return 1 if old else 0


if __name__ == "__main__":
    sys.exit(main())
