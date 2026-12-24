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

OPERATION = re.compile(r"^// operation (\w+): node (\d+)$")
FIELD = re.compile(r"^// (packet|allowed|result|tolerance): (.+)$")
FUNCTION = re.compile(r"^float LiberaFormula(\w+)\(([^)]*)\)")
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
            current = {"name": match[1], "node": int(match[2])}
        elif current is not None and (match := FIELD.match(line)):
            if match[1] in current:
                raise Problem(f"{current['name']}: {match[1]} is given twice")
            current[match[1]] = match[2].strip()
        elif match := FUNCTION.match(line):
            if current is None or match[1] != current["name"]:
                raise Problem(f"line {index + 1}: LiberaFormula{match[1]} has no `// operation {match[1]}: node N` directly above it")
            body = [line]
            while body[-1] != "}" and not (len(body) == 1 and line.endswith("}")):
                index += 1
                if index == len(lines):
                    raise Problem(f"{current['name']}: the function has no end (a line with only a closing brace)")
                body.append(lines[index])
            current["body"] = body
            operations.append(finish(current, match[2], gpu_numbers))
            current = None
        elif line.strip() and not line.startswith("//"):
            raise Problem(f"line {index + 1}: only described functions may stand here: {line.strip()}")
        index += 1
    if current:
        raise Problem(f"{current['name']}: no function follows its description")
    for key in ("name", "node"):
        values = [operation[key] for operation in operations]
        if len(set(values)) != len(values):
            raise Problem(f"two operations have the same {key}")
    return operations


def finish(operation: dict, parameters: str, gpu_numbers: dict[str, int]) -> dict:
    name = operation["name"]
    inputs = []
    for parameter in parameters.split(","):
        kind, _, parameter_name = parameter.strip().partition(" ")
        if kind != "float" or not parameter_name.isidentifier():
            raise Problem(f"{name}: parameter {parameter.strip()!r} is not `float NAME`")
        inputs.append(parameter_name)
    if len(inputs) > MAX_INPUTS:
        raise Problem(f"{name}: at most {MAX_INPUTS} inputs")
    packet = [item.strip() for item in operation.get("packet", ", ".join(inputs)).split(",")]
    if sorted(packet) != sorted(inputs):
        raise Problem(f"{name}: packet names {packet}, the function has {inputs}")
    if operation.get("result", "finite") != "finite":
        raise Problem(f"{name}: result can only be `finite`")
    if not operation.get("tolerance", "").isdigit():
        raise Problem(f"{name}: tolerance must be a whole number of float steps")
    if name not in gpu_numbers:
        raise Problem(f"{name}: no GPU instruction of that name in {OPERATIONS.name}")
    return operation | {"inputs": inputs, "packet": packet, "gpu": gpu_numbers[name], "tolerance": int(operation["tolerance"])}


def cpp(text: str) -> str:
    return FLOAT.sub(r"\1f", text)


def render_cpu(operations: list[dict]) -> str:
    lines = [NOTE, "// The CPU VM's nodes and batch loops call these; an input that is not allowed is their error.", "#pragma once", "",
             '#include "../Math/LbFloatPolicy.h"', '#include "../Gpu/LbLslCpp.h"', "", "#include <cstdint>", "",
             "namespace liberafx::vm_formula", "{", "using gpu_reference::abs;", "using gpu_reference::ceil;", "using gpu_reference::floor;", "",
             "// Bits rather than std::isfinite: some MSVC toolsets call out for each element.",
             "inline bool LiberaFinite(float x) noexcept { return (gpu_reference::asuint(x) & 0x7f800000u) != 0x7f800000u; }"]
    for operation in operations:
        allowed = cpp(operation.get("allowed", "true"))
        parameters = ", ".join(f"float {name}" if re.search(rf"\b{name}\b", allowed) else "float" for name in operation["inputs"])
        lines += ["", "inline " + cpp(operation["body"][0]), *map(cpp, operation["body"][1:]),
                  f"struct {operation['name']} final", "{", f"    static constexpr unsigned kInputs = {len(operation['inputs'])};",
                  f"    static constexpr bool kLimited = {'true' if 'allowed' in operation else 'false'};",
                  f"    static constexpr bool kFinite = {'true' if 'result' in operation else 'false'};",
                  f"    static bool allowed({parameters}) noexcept {{ return {allowed}; }}",
                  "    template <typename... Inputs> static float value(Inputs... inputs) noexcept "
                  f"{{ return LiberaFormula{operation['name']}(inputs...); }}", "};"]
    lines += ["", "// For the recorded reference (Core/tests/Vm/FormulaTests.cpp). packet: which input each GPU operand is.",
              "struct LbVmFormulaInfo final", "{", "    const char* name;", "    std::uint8_t node;", "    std::uint16_t gpuInstruction;",
              "    std::uint8_t inputCount;", f"    std::uint8_t packet[{MAX_INPUTS}];", "    std::uint32_t gpuTolerance;", "};",
              f"inline constexpr LbVmFormulaInfo kLbVmFormulas[{len(operations)}] = {{"]
    for operation in operations:
        order = [str(operation["inputs"].index(name)) for name in operation["packet"]]
        lines.append(f'    {{"{operation["name"]}", {operation["node"]}, {operation["gpu"]}, {len(order)}, {{{", ".join(order)}}}, {operation["tolerance"]}}},')
    return "\n".join(lines + ["};", "} // namespace liberafx::vm_formula", ""])


def render_gpu(operations: list[dict]) -> str:
    lines = [NOTE, "// LiberaGpuNAME is the GPU VM's rule for errors around the formula: 0 for an input that is not allowed.",
             "// Portable Libera shader source: see docs/design/shader-sdk.md.", "",
             "bool LiberaFinite(float x) { return (asuint(x) & 0x7f800000u) != 0x7f800000u; }"]
    for operation in operations:
        allowed = [f"LiberaFinite({name})" for name in operation["inputs"]]
        if "allowed" in operation:
            allowed.append(operation["allowed"])
        parameters = ", ".join(f"float {name}" for name in operation["packet"])
        lines += ["", *operation["body"], f"float LiberaGpu{operation['name']}({parameters})", "{",
                  f"    return {' && '.join(allowed)} ? LiberaFormula{operation['name']}({', '.join(operation['inputs'])}) : 0.0;", "}"]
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
