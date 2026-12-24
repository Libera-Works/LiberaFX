#!/usr/bin/env python3
"""Write the CPU's and the GPU's form of the VM operations from their one source, Core/Shared/Vm/Formulas.lsl (#395):
Core/Source/Vm/LbVmFormulas.generated.h and Core/Shared/Shaders/GpuShared/VmFormulas.generated.lsl.

The source says how an operation is described. Run this after editing it; --check writes nothing and fails when a
generated file is old (ctest liberafx_vm_formulas_generated and the tool tests run it).
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Core" / "Shared" / "Vm" / "Formulas.lsl"
CPU_TARGET = ROOT / "Core" / "Source" / "Vm" / "LbVmFormulas.generated.h"
GPU_TARGET = ROOT / "Core" / "Shared" / "Shaders" / "GpuShared" / "VmFormulas.generated.lsl"
OPERATIONS = ROOT / "Editor" / "Assets" / "Vm" / "Operations.json"
NOTE = "// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT."
MAX_INPUTS = 4
ERRORS = ("InvalidArgument", "DivideByZero", "NonFinite")

OPERATION = re.compile(r"^// operation (\w+): nodes? (\d+(?:, \d+)*)$")
FIELD = re.compile(r"^// (packet|shared|precision|allowed|error|result|terms|tolerance): (.+)$")
FUNCTION = re.compile(r"^(float[34]?) LiberaFormula(\w+)\(([^)]*)\)")
LANES = {"float": 1, "float3": 3, "float4": 4}
FLOAT = re.compile(r"(?<![\w.])(\d+\.\d+(?:e[-+]?\d+)?)(?![\w.])")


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
            current = {"name": match[1], "nodes": [int(node) for node in match[2].split(", ")]}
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
    nodes = [node for operation in operations for node in operation["nodes"]]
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
    if len(operation["nodes"]) != (3 if lanes == 4 else 1):
        raise Problem(f"{name}: a function of {vector} has {'three nodes, for 2, 3 and 4 lanes' if lanes == 4 else 'one node'}")
    if lanes > 1 and (others := [key for key in ("packet", "shared", "allowed") if key in operation]):
        raise Problem(f"{name}: {others[0]} is only for functions of float")
    packet, fixed = [], {}
    for item in operation.get("packet", ", ".join(inputs)).split(","):
        parameter_name, equals, number = (part.strip() for part in item.partition("="))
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
    if name not in gpu_numbers:
        raise Problem(f"{name}: no GPU instruction of that name in {OPERATIONS.name}")
    return operation | {"type": vector, "lanes": lanes, "resultLanes": LANES[result], "inputs": inputs, "packet": packet, "fixed": fixed, "gpu": gpu_numbers[name], "tolerance": int(operation["tolerance"])}


def cpp(text: str) -> str:
    return FLOAT.sub(r"\1f", text).replace("LIBERA_LOOP ", "")


def cpu_body(operation: dict) -> list[str]:
    """The function in C++. With `precision: double` its numbers are double and its LiberaMath functions Core's own; the parameters stay float,
    so that a function of a parameter is the one that Core has for float, which is rounded already."""
    if "precision" not in operation:
        return ["inline " + cpp(operation["body"][0]), *map(cpp, operation["body"][1:])]
    head, brace, rest = operation["body"][0].partition(")")
    text = "\n".join([rest, *operation["body"][1:]])
    text = re.sub(r"\bfloat\b", "double", text)
    text = re.sub(r"\b(max|sqrt|clamp)\(", r"std::\1(", text)
    text = re.sub(r"\bLiberaMath(\w)(\w*)\(", lambda match: f"math::deterministic::{match[1].lower()}{match[2]}(", text)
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
    lines = [NOTE, "// The CPU VM's nodes and batch loops call these; an input that is not allowed is their error.", "#pragma once", "",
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
            terms = cpp(operation["terms"])
            lines += [f"    static float terms({signature(operation, terms)}) noexcept {{ return {terms}; }}",
                      f"    static float termsOf(const float* inputs) noexcept {{ return terms({numbers}); }}"]
        lines.append("};")
    lines += ["", "// For the recorded reference (Core/tests/Vm/FormulaTests.cpp). packet: which input each GPU operand is. fixedInput: the input",
              "// that has no operand (kLbVmNoInput: none), and the number that the GPU takes for it. terms: what gpuTolerance is measured",
              "// against, if not the result.",
              "inline constexpr std::uint8_t kLbVmNoInput = 255;",
              "struct LbVmFormulaInfo final", "{", "    const char* name;", "    std::uint8_t node;", "    std::uint16_t gpuInstruction;",
              "    std::uint8_t lanes; // of an input: 1, or the whole vector that the node takes", "    std::uint8_t resultLanes;",
              "    std::uint8_t narrow[2]; // the nodes for 2 and 3 lanes, else 0",
              "    std::uint8_t inputCount;", "    std::uint8_t operandCount;",
              f"    std::uint8_t packet[{MAX_INPUTS}];", "    std::uint8_t fixedInput;", "    float fixedValue;", "    bool finite;", "    Result error;",
              "    float (*terms)(const float* inputs) noexcept;", "    std::uint32_t gpuTolerance;", "};",
              f"inline constexpr LbVmFormulaInfo kLbVmFormulas[{len(operations)}] = {{"]
    for operation in operations:
        order = [str(operation["inputs"].index(name)) for name in operation["packet"]]
        fixed = [(str(operation["inputs"].index(name)), cpp(number)) for name, number in operation["fixed"].items()] or [("kLbVmNoInput", "0.0f")]
        lines.append(f'    {{"{operation["name"]}", {operation["nodes"][-1]}, {operation["gpu"]}, {operation["lanes"]}, {operation["resultLanes"]}, '
                     f'{{{", ".join(map(str, operation["nodes"][:-1] or [0, 0]))}}}, {len(operation["inputs"])}, {len(order)}, {{{", ".join(order)}}}, '
                     f'{fixed[0][0]}, {fixed[0][1]}, {"true" if "result" in operation else "false"}, '
                     f'Result::{operation.get("error", ERRORS[0])}, {operation["name"] + "::termsOf" if "terms" in operation else "nullptr"}, {operation["tolerance"]}}},')
    return "\n".join(lines + ["};", "} // namespace liberafx::vm_formula", ""])


def render_gpu(operations: list[dict]) -> str:
    lines = [NOTE, "// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed and for a result that is not finite.",
             "// Portable Libera shader source: see docs/design/shader-sdk.md.", "",
             "bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }",
             "bool LiberaFinite(float3 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z); }",
             "bool LiberaFinite(float4 v) { return LiberaFinite(v.x) && LiberaFinite(v.y) && LiberaFinite(v.z) && LiberaFinite(v.w); }"]
    for operation in operations:
        allowed = [f"LiberaFinite({name})" for name in operation["packet"]]
        if "allowed" in operation:
            allowed.append(operation["allowed"])
        parameters = ", ".join(f"{operation['type']} {name}" for name in operation["packet"])
        result = "float" if operation["resultLanes"] == 1 else operation["type"]
        zero = {1: "0.0", 3: "float3(0.0, 0.0, 0.0)", 4: "float4(0.0, 0.0, 0.0, 0.0)"}[operation["resultLanes"]]
        value = f"{' && '.join(allowed)} ? LiberaFormula{operation['name']}({', '.join(operation['inputs'])}) : {zero};"
        lines += ["", *operation["body"], f"{result} LiberaGpu{operation['name']}({parameters})", "{",
                  *(f"    float {name} = {number};" for name, number in operation["fixed"].items())]
        lines += [f"    return {value}", "}"] if "result" in operation else [f"    {result} value = {value}", f"    return LiberaFinite(value) ? value : {zero};", "}"]
    return "\n".join(lines + [""])


def gpu_numbers() -> dict[str, int]:
    return {entry["id"]: entry["op"] for entry in json.loads(OPERATIONS.read_text(encoding="utf-8"))["gpuInstructions"]["opcodes"]}


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-VmFormulas.py", *(path.relative_to(ROOT).as_posix() for path in (SOURCE, OPERATIONS, CPU_TARGET, GPU_TARGET))]


def main() -> int:
    try:
        operations = parse(SOURCE.read_text(encoding="utf-8"), gpu_numbers())
    except Problem as problem:
        print(f"{SOURCE}: {problem}", file=sys.stderr)
        return 1
    old = False
    for target, content in ((CPU_TARGET, render_cpu(operations)), (GPU_TARGET, render_gpu(operations))):
        if "--check" not in sys.argv:
            target.write_text(content, encoding="utf-8", newline="\n")
        elif not target.exists() or target.read_text(encoding="utf-8") != content:
            print(f"{target} is old: run python Tools/Write-VmFormulas.py", file=sys.stderr)
            old = True
    return 1 if old else 0


if __name__ == "__main__":
    sys.exit(main())
