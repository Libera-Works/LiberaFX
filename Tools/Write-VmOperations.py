#!/usr/bin/env python3
"""Write the VM operation tables from Assets/Vm/Operations.json (#144): the C++ header
Runtime/include/liberafx/LbVmOperations.generated.h and the C# table Services/Compilation/VmOperations.generated.cs.
#291 (docs/design/shared-contracts.md): also the GPU packet instruction opcodes (the file's gpuInstructions part):
Runtime/include/liberafx/gpu/LbGpuInstructions.generated.h and Gpu/LiberaGpu.Core/GpuInstructionOpcode.generated.cs,
and a scan of the GPU interpreter shaders: every number they compare `op` with must be a listed opcode, and every listed
opcode must be handled by one of them.

The VM opcode is (operation, types): the compiler picks one from the resolved port types and the runtime dispatches on
it with no per-lane loop. docs/design/vm-typed-values.md, "Opcode x type specialisation". Run after editing
Operations.json; --check fails when the header is out of date (ctest liberafx_vm_operations_generated runs it).
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Assets" / "Vm" / "Operations.json"
TARGET = ROOT / "Runtime" / "include" / "liberafx" / "LbVmOperations.generated.h"
CSHARP_TARGET = ROOT / "Services" / "Compilation" / "VmOperations.generated.cs"
GPU_TARGET = ROOT / "Runtime" / "include" / "liberafx" / "gpu" / "LbGpuInstructions.generated.h"
GPU_CSHARP_TARGET = ROOT / "Gpu" / "LiberaGpu.Core" / "GpuInstructionOpcode.generated.cs"
# The shaders that interpret LGPK instructions (WorldField.lsl has an `op` of its own: SDF combine modes).
GPU_INTERPRETERS = [
    "Runtime/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl",
    "Runtime/Shared/Shaders/GpuParticle/GpuParticle.lsl",
    "Runtime/Shared/Shaders/GpuRenderGraph/GpuRenderGraphEval.lsl",
    "Runtime/Shared/Shaders/GpuTopologyCustom/GpuTopologyCustom.lsl",
    "Runtime/Shared/Shaders/GpuTopologyRender/GpuTopologyRender.lsl",
]
OP_EQUALS = re.compile(r"\bop\s*==\s*(\d+)u")
OP_RANGE = re.compile(r"\bop\s*>=\s*(\d+)u\s*&&\s*op\s*<=\s*(\d+)u")
MAX_INPUTS = 4
MAX_OUTPUTS = 4
SIGNATURE = re.compile(r"^\s*([A-Za-z][A-Za-z0-9]*)\s*:\s*([A-Z0-9, ]+?)\s*->\s*(.+?)\s*$")


def alignment(words: int) -> int:
    return 4 if words >= 3 else words


def parse(data):
    types = {entry["suffix"]: entry for entry in data["types"]}
    operations = []
    seen = set()
    for group in data["operations"]:
        for text in group["signatures"]:
            match = SIGNATURE.match(text)
            if not match:
                raise SystemExit(f"bad signature: {text!r}")
            op_id, inputs_text, outputs_text = match.groups()
            if op_id in seen:
                raise SystemExit(f"duplicate operation id {op_id}")
            seen.add(op_id)
            inputs = [item.strip() for item in inputs_text.split(",")]
            outputs = []
            for item in outputs_text.split(","):
                name, _, suffix = item.strip().rpartition(":")
                outputs.append((name or "value", suffix))
            for suffix in inputs + [suffix for _, suffix in outputs]:
                if suffix not in types:
                    raise SystemExit(f"{op_id}: unknown type {suffix}")
            if len(inputs) > MAX_INPUTS or len(outputs) > MAX_OUTPUTS:
                raise SystemExit(f"{op_id}: at most {MAX_INPUTS} inputs and {MAX_OUTPUTS} outputs")
            offsets = []
            cursor = 0
            for _, suffix in outputs:
                words = types[suffix]["words"]
                align = alignment(words)
                cursor = (cursor + align - 1) // align * align
                offsets.append(cursor)
                cursor += words
            operations.append({
                "id": op_id, "operation": group["operation"], "inputs": inputs, "outputs": outputs,
                "offsets": offsets, "resultWords": cursor,
                "inputWords": sum(types[suffix]["words"] for suffix in inputs),
                "batch": group.get("batch", True),
            })
    system = [entry["id"] for entry in data.get("system", [])]
    for op_id in system:
        if op_id in seen:
            raise SystemExit(f"duplicate operation id {op_id}")
        seen.add(op_id)
    return data["types"], operations, system


def render() -> str:
    data = json.loads(SOURCE.read_text(encoding="utf-8"))
    types, operations, system = parse(data)
    type_names = {entry["suffix"]: entry["name"] for entry in types}
    lines = [
        "// Generated from Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace liberafx::vm {",
        "",
        "enum class LbVmType : std::uint8_t {",
        "    None = 0,",
    ]
    for index, entry in enumerate(types, start=1):
        lines.append(f"    {entry['name']} = {index},")
    lines += ["};", "",
              f"inline constexpr std::uint8_t kLbVmTypeCount = {len(types) + 1};",
              "inline constexpr std::uint8_t kLbVmTypeWords[kLbVmTypeCount] = {0, "
              + ", ".join(str(entry["words"]) for entry in types) + "};",
              "", "enum class LbVmOp : std::uint16_t {", "    None = 0,"]
    for index, operation in enumerate(operations, start=1):
        lines.append(f"    {operation['id']} = {index},")
    for index, op_id in enumerate(system, start=len(operations) + 1):
        lines.append(f"    {op_id} = {index},")
    lines += ["};", "",
              "// Table operations are 1 .. kLbVmOpCount - 1; the system instructions (Runtime/BYTECODE.md) follow them.",
              f"inline constexpr std::uint16_t kLbVmOpCount = {len(operations) + 1};",
              f"inline constexpr std::uint16_t kLbVmFirstSystemOp = {len(operations) + 1};",
              f"inline constexpr std::uint16_t kLbVmOpLimit = {len(operations) + len(system) + 1};",
              f"inline constexpr std::uint8_t kLbVmMaxInputs = {MAX_INPUTS};",
              f"inline constexpr std::uint8_t kLbVmMaxOutputs = {MAX_OUTPUTS};",
              "",
              "// Outputs live in one result record: output i starts at outputOffsets[i] words.",
              "struct LbVmOperationInfo final {",
              "    const char* id;",
              "    const char* operation;",
              "    std::uint8_t inputCount;",
              "    LbVmType inputs[kLbVmMaxInputs];",
              "    std::uint8_t outputCount;",
              "    LbVmType outputs[kLbVmMaxOutputs];",
              "    std::uint8_t outputOffsets[kLbVmMaxOutputs];",
              "    const char* outputNames[kLbVmMaxOutputs];",
              "    std::uint8_t inputWords;",
              "    std::uint8_t resultWords;",
              "    bool batch;",
              "};",
              "",
              "inline constexpr LbVmOperationInfo kLbVmOperations[kLbVmOpCount] = {",
              '    {"None", "", 0, {}, 0, {}, {}, {}, 0, 0, false},']

    def type_list(suffixes, size):
        items = [f"LbVmType::{type_names[suffix]}" for suffix in suffixes]
        items += ["LbVmType::None"] * (size - len(items))
        return "{" + ", ".join(items) + "}"

    for operation in operations:
        outputs = [suffix for _, suffix in operation["outputs"]]
        names = [f'"{name}"' for name, _ in operation["outputs"]] + ["nullptr"] * (MAX_OUTPUTS - len(outputs))
        offsets = operation["offsets"] + [0] * (MAX_OUTPUTS - len(outputs))
        lines.append(
            f'    {{"{operation["id"]}", "{operation["operation"]}", {len(operation["inputs"])}, '
            f'{type_list(operation["inputs"], MAX_INPUTS)}, {len(outputs)}, {type_list(outputs, MAX_OUTPUTS)}, '
            f'{{{", ".join(str(offset) for offset in offsets)}}}, {{{", ".join(names)}}}, '
            f'{operation["inputWords"]}, {operation["resultWords"]}, {"true" if operation["batch"] else "false"}}},')
    lines += ["};", "", "} // namespace liberafx::vm", ""]
    return "\n".join(lines)


def render_csharp() -> str:
    data = json.loads(SOURCE.read_text(encoding="utf-8"))
    types, operations, system = parse(data)
    type_names = {entry["suffix"]: entry["name"] for entry in types}
    lines = [
        "// Generated from Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "namespace LiberaFx.Services.Compilation;",
        "",
        "/// <summary>VM value types, numbered as in the C++ LbVmType and the custom node ABI.</summary>",
        "public enum VmType : byte",
        "{",
        "    None = 0,",
    ]
    for index, entry in enumerate(types, start=1):
        lines.append(f"    {entry['name']} = {index},")
    lines += ["}", "", "/// <summary>VM opcodes: the table operations, then the system instructions (Runtime/BYTECODE.md).</summary>",
              "public enum VmOp : ushort", "{", "    None = 0,"]
    for index, operation in enumerate(operations, start=1):
        lines.append(f"    {operation['id']} = {index},")
    for index, op_id in enumerate(system, start=len(operations) + 1):
        lines.append(f"    {op_id} = {index},")
    lines += ["}", "",
              "public readonly record struct VmOperationInfo(string Id, string Operation, VmType[] Inputs, VmType[] Outputs,",
              "    int[] OutputOffsets, string[] OutputNames, int ResultWords, bool Batch);",
              "",
              "public static class VmOperations",
              "{",
              f"    public const ushort FirstSystemOp = {len(operations) + 1};",
              "    public static readonly int[] TypeWords = [0, " + ", ".join(str(entry["words"]) for entry in types) + "];",
              "",
              "    /// <summary>Indexed by <see cref=\"VmOp\"/>; only the table operations (1 .. FirstSystemOp - 1).</summary>",
              "    public static readonly VmOperationInfo[] Table =",
              "    [",
              '        new("None", "", [], [], [], [], 0, false),']

    def types_of(suffixes):
        return "[" + ", ".join(f"VmType.{type_names[suffix]}" for suffix in suffixes) + "]"

    for operation in operations:
        outputs = [suffix for _, suffix in operation["outputs"]]
        names = "[" + ", ".join(f'"{name}"' for name, _ in operation["outputs"]) + "]"
        offsets = "[" + ", ".join(str(offset) for offset in operation["offsets"]) + "]"
        lines.append(
            f'        new("{operation["id"]}", "{operation["operation"]}", {types_of(operation["inputs"])}, '
            f'{types_of(outputs)}, {offsets}, {names}, {operation["resultWords"]}, '
            f'{"true" if operation["batch"] else "false"}),')
    lines += ["    ];", "}", ""]
    return "\n".join(lines)


def parse_gpu(data):
    """The GPU instruction opcodes, checked: unique numbers and ids, and a cpu link that names a CPU operation group
    or operation id of the same file."""
    types, operations, system = parse(data)
    cpu = {operation["id"] for operation in operations} | {operation["operation"] for operation in operations}
    entries = data["gpuInstructions"]["opcodes"]
    numbers, ids = set(), set()
    for entry in entries:
        if entry["op"] in numbers or entry["id"] in ids:
            raise SystemExit(f"duplicate GPU opcode {entry['op']} {entry['id']}")
        numbers.add(entry["op"])
        ids.add(entry["id"])
        if "cpu" in entry and entry["cpu"] not in cpu:
            raise SystemExit(f"GPU opcode {entry['id']}: unknown CPU operation {entry['cpu']}")
    return sorted(entries, key=lambda entry: entry["op"])


def render_gpu() -> str:
    entries = parse_gpu(json.loads(SOURCE.read_text(encoding="utf-8")))
    lines = [
        "// Generated from Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "// #291 GPU packet (LGPK) instruction opcodes: the numbers the GPU interpreters dispatch on.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace liberafx::gpu {",
        "",
        "enum class LbGpuInstruction : std::uint32_t {",
    ]
    for entry in entries:
        lines.append(f"    {entry['id']} = {entry['op']},")
    lines += ["};", "",
              f"inline constexpr std::uint32_t kLbGpuInstructionLimit = {entries[-1]['op'] + 1};",
              "",
              "// The CPU VM operation (group or id in Assets/Vm/Operations.json) an instruction shares its meaning with.",
              "struct LbGpuInstructionInfo final {",
              "    LbGpuInstruction op;",
              "    const char* id;",
              "    const char* cpu; // empty when there is no CPU twin",
              "};",
              "",
              f"inline constexpr LbGpuInstructionInfo kLbGpuInstructions[{len(entries)}] = {{"]
    for entry in entries:
        lines.append(f'    {{LbGpuInstruction::{entry["id"]}, "{entry["id"]}", "{entry.get("cpu", "")}"}},')
    lines += ["};", "", "} // namespace liberafx::gpu", ""]
    return "\n".join(lines)


def render_gpu_csharp() -> str:
    entries = parse_gpu(json.loads(SOURCE.read_text(encoding="utf-8")))
    lines = [
        "// Generated from Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "namespace LiberaGpu.Core;",
        "",
        "/// <summary>#291 GPU packet (LGPK) instruction opcodes, as the GPU interpreters dispatch on them",
        "/// (Runtime/include/liberafx/gpu/LbGpuInstructions.generated.h has the same numbers).</summary>",
        "public enum GpuInstructionOpcode : uint",
        "{",
    ]
    for entry in entries:
        if "comment" in entry:
            lines.append(f"    /// <summary>{entry['comment'].replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')}</summary>")
        lines.append(f"    {entry['id']} = {entry['op']},")
    lines += ["}", ""]
    return "\n".join(lines)


def scan_gpu_interpreters() -> list[str]:
    """Problems between the opcode table and the interpreter shaders: an unlisted number, or a listed opcode no
    interpreter handles."""
    entries = parse_gpu(json.loads(SOURCE.read_text(encoding="utf-8")))
    listed = {entry["op"]: entry["id"] for entry in entries}
    handled = set()
    problems = []
    for relative in GPU_INTERPRETERS:
        for number, line in enumerate((ROOT / relative).read_text(encoding="utf-8").splitlines(), start=1):
            for match in OP_EQUALS.finditer(line):
                value = int(match.group(1))
                handled.add(value)
                if value not in listed:
                    problems.append(f"{relative}:{number}: op == {value}u is not a GPU opcode in {SOURCE.name}")
            for match in OP_RANGE.finditer(line):
                low, high = int(match.group(1)), int(match.group(2))
                handled.update(range(low, high + 1))
                for value in range(low, high + 1):
                    if value not in listed:
                        problems.append(f"{relative}:{number}: op {low}..{high} includes {value}, not a GPU opcode")
    for entry in entries:
        value, op_id = entry["op"], entry["id"]
        if entry.get("inPackets", True) and value not in handled:
            problems.append(f"GPU opcode {op_id} ({value}) is handled by no interpreter shader")
    return problems


def main() -> int:
    outputs = [(TARGET, render()), (CSHARP_TARGET, render_csharp()),
               (GPU_TARGET, render_gpu()), (GPU_CSHARP_TARGET, render_gpu_csharp())]
    problems = scan_gpu_interpreters()
    for problem in problems:
        print(problem, file=sys.stderr)
    if problems:
        return 1
    if "--check" in sys.argv:
        stale = False
        for target, content in outputs:
            current = target.read_text(encoding="utf-8") if target.exists() else ""
            if current.replace("\r\n", "\n") != content:
                print(f"{target} is out of date: run python Tools/Write-VmOperations.py", file=sys.stderr)
                stale = True
        return 1 if stale else 0
    for target, content in outputs:
        target.write_text(content, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
