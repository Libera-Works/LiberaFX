#!/usr/bin/env python3
"""Write the VM operation tables from Editor/Assets/Vm/Operations.json (#144): the C++ header
Core/include/liberafx/engine/Vm/LbVmOperations.generated.h and the C# table Converter/Cpu/VmOperations.generated.cs.
#291 (docs/design/shared-contracts.md): also the GPU packet instruction opcodes (the file's gpuInstructions part):
Core/include/liberafx/engine/Gpu/LbGpuInstructions.generated.h and Converter/Gpu/GpuInstructionOpcode.generated.cs,
#318: also the GPU operators of the built-in node pack, from Converter/Gpu.Nodes/operators.json and the numbers here, into
Converter/Gpu/GpuOperators.generated.cs (Tools/liberatools/gpu_operators.py); an operator missing in one of the two files
is an error. And a scan of the GPU interpreter shaders: every number they compare `op` with must be a listed opcode, and every listed
opcode must be handled by one of them.

The VM opcode is (operation, types): the compiler picks one from the resolved port types and the runtime dispatches on
it with no per-lane loop. docs/design/vm-typed-values.md, "Opcode x type specialisation". Run after editing
Operations.json; --check fails when the header is out of date (ctest liberafx_vm_operations_generated runs it).
"""
import hashlib
import json
import pathlib
import re
import sys

from liberatools import gpu_operators

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Editor" / "Assets" / "Vm" / "Operations.json"
TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Vm" / "LbVmOperations.generated.h"
CSHARP_TARGET = ROOT / "Converter" / "Cpu" / "VmOperations.generated.cs"
GPU_TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Gpu" / "LbGpuInstructions.generated.h"
GPU_CSHARP_TARGET = ROOT / "Converter" / "Gpu" / "GpuInstructionOpcode.generated.cs"
GPU_OPERATORS = ROOT / "Converter" / "Gpu.Nodes" / "operators.json"
GPU_OPERATORS_TARGET = ROOT / "Converter" / "Gpu" / "GpuOperators.generated.cs"
# The shaders that interpret LGPK instructions (WorldField.lsl has an `op` of its own: SDF combine modes).
GPU_INTERPRETERS = [
    "Core/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl",
    "Core/Shared/Shaders/GpuParticle/GpuParticle.lsl",
    "Core/Shared/Shaders/GpuRenderGraph/GpuRenderGraphEval.lsl",
    "Core/Shared/Shaders/GpuTopologyCustom/GpuTopologyCustom.lsl",
    "Core/Shared/Shaders/GpuTopologyRender/GpuTopologyRender.lsl",
]
GPU_PARTICLE_INTERPRETER = GPU_INTERPRETERS[:2]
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
        cannot_fail = group.get("cannotFail", False)
        cannot_fail = True if cannot_fail is True else set(cannot_fail or [])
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
                "flags": [] if cannot_fail is True or op_id in cannot_fail else ["mayFail"],
            })
        if cannot_fail is not True and (unknown := cannot_fail - {operation["id"] for operation in operations}):
            raise SystemExit(f"cannotFail names no operation of {group['operation']}: {', '.join(sorted(unknown))}")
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
        "// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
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
              "// Table operations are 1 .. kLbVmOpCount - 1; the system instructions (docs/design/bytecode.md) follow them.",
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


def ir_flags(names, what: str) -> str:
    if unknown := set(names) - set(IR_FLAGS):
        raise SystemExit(f"{what}: unknown flags {', '.join(sorted(unknown))}")
    return " | ".join(f"IrFlags.{name[0].upper()}{name[1:]}" for name in names) or "IrFlags.None"


def render_csharp() -> str:
    data = json.loads(SOURCE.read_text(encoding="utf-8"))
    types, operations, system = parse(data)
    type_names = {entry["suffix"]: entry["name"] for entry in types}
    lines = [
        "// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "using LiberaFx.Converter.Ir;",
        "",
        "namespace LiberaFx.Converter.Cpu;",
        "",
        "/// <summary>VM value types, numbered as in the C++ LbVmType and the custom node ABI.</summary>",
        "public enum VmType : byte",
        "{",
        "    None = 0,",
    ]
    for index, entry in enumerate(types, start=1):
        lines.append(f"    {entry['name']} = {index},")
    lines += ["}", "", "/// <summary>VM opcodes: the table operations, then the system instructions (docs/design/bytecode.md).</summary>",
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
    lines += ["    ];", "",
              "    /// <summary>#395: what the passes of the converter know about an instruction, by <see cref=\"VmOp\"/>, the system instructions too.</summary>",
              "    internal static readonly IrFlags[] Flags =",
              "    [",
              "        IrFlags.None,",
              *(f"        {ir_flags(operation['flags'], operation['id'])}," for operation in operations),
              *(f"        {ir_flags(entry['flags'], entry['id'])}," for entry in data["system"]),
              "    ];", "}", ""]
    return "\n".join(lines)


# #294 (docs/design/shared-contracts.md 8.6): the pack the shipped operators belong to, by name, and its numbers.
GPU_PACK = "libera.nodes.gpu"
GPU_PACK_NUMBERS = 1024
GPU_INSTRUCTION_BYTES = 32
# Raise it when an instruction that exists changes its meaning, its operands or its place: every package must then be exported again. A new
# instruction does not count: a packet names the operators it uses, and an engine that lacks one says which (#395).
GPU_CONTRACT = 1
# #395: what the converter's passes know about an operation, the flags of Converter/Ir/IrOperation.cs.
IR_FLAGS = ("mayFail", "laneByLane", "readsParticle", "readsOutside", "hasEffect", "idempotent", "constant", "lane", "noValue")


def gpu_table_hash() -> str:
    """The instruction table hash of the built-in pack: 8 hex digits over the version of the contract and the layout."""
    text = f"{GPU_PACK}\ninstruction {GPU_INSTRUCTION_BYTES}\ncontract {GPU_CONTRACT}\n"
    return hashlib.sha256(text.encode("utf-8")).hexdigest()[:8]


def gpu_packet_hash(table: str) -> str:
    """Word 6 of an LGPK header whose packet uses the built-in pack only: FNV-1a over its "id=table" line."""
    value = 2166136261
    for byte in f"{GPU_PACK}={table}\n".encode("utf-8"):
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return f"{value:08x}"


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
        if not 0 <= entry["op"] < GPU_PACK_NUMBERS:
            raise SystemExit(f"GPU opcode {entry['id']}: {entry['op']} is outside 0..{GPU_PACK_NUMBERS - 1}, the numbers of {GPU_PACK}")
        if "cpu" in entry and entry["cpu"] not in cpu:
            raise SystemExit(f"GPU opcode {entry['id']}: unknown CPU operation {entry['cpu']}")
        ir_flags(entry.get("flags", []), f"GPU opcode {entry['id']}")
    return sorted(entries, key=lambda entry: entry["op"])


def render_gpu() -> str:
    entries = parse_gpu(json.loads(SOURCE.read_text(encoding="utf-8")))
    lines = [
        "// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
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
              "// #294: the pack these operators belong to by name, the first number of other packs, and this table's hash.",
              f'inline constexpr char kLbGpuBuiltInPack[] = "{GPU_PACK}";',
              f"inline constexpr std::uint32_t kLbGpuPackNumbers = {GPU_PACK_NUMBERS};",
              f"inline constexpr std::uint32_t kLbGpuBuiltInTableHash = 0x{gpu_table_hash()}u;",
              f"inline constexpr std::uint32_t kLbGpuBuiltInPacketHash = 0x{gpu_packet_hash(gpu_table_hash())}u; // LGPK header word 6",
              f"inline constexpr std::uint32_t kLbGpuTableInstructionBytes = {GPU_INSTRUCTION_BYTES};",
              "",
              "// The CPU VM operation (group or id in Editor/Assets/Vm/Operations.json) an instruction shares its meaning with.",
              "struct LbGpuInstructionInfo final {",
              "    LbGpuInstruction op;",
              "    const char* id;",
              "    const char* cpu; // empty when there is no CPU twin",
              "};",
              "",
              f"inline constexpr LbGpuInstructionInfo kLbGpuInstructions[{len(entries)}] = {{"]
    for entry in entries:
        lines.append(f'    {{LbGpuInstruction::{entry["id"]}, "{entry["id"]}", "{entry.get("cpu", "")}"}},')
    lines += ["};", "",
              "// The instructions of a Spawn or Update packet, without those of project packs.",
              "constexpr auto gpuInstructionInKernel(std::uint32_t op) noexcept -> bool",
              "{",
              "    switch (static_cast<LbGpuInstruction>(op)) {",
              *(f"    case LbGpuInstruction::{entry['id']}:" for entry in entries if entry.get("inPackets", True) and entry["op"] != 0),
              "        return true;",
              "    default:",
              "        return false;",
              "    }",
              "}", "",
              "// The instructions of a Render-stage packet: those of the operators with renderGraph in Converter/Gpu.Nodes/operators.json, and",
              "// what the converter makes by itself. Constants stand in the pool, not in an instruction.",
              "constexpr auto gpuInstructionInRenderGraph(std::uint32_t op) noexcept -> bool",
              "{",
              "    switch (static_cast<LbGpuInstruction>(op)) {",
              *(f"    case LbGpuInstruction::{entry['id']}:" for entry in entries if entry.get("inPackets", True) and entry["id"] in render_instructions()),
              "        return true;",
              "    default:",
              "        return false;",
              "    }",
              "}", "",
              "} // namespace liberafx::gpu", ""]
    return "\n".join(lines)


def render_instructions() -> set[str]:
    """The ids of the instructions that a Render-stage packet may have. WriteAttribute is an output of the graph, CurveLut an F-Curve."""
    operators = json.loads(GPU_OPERATORS.read_text(encoding="utf-8"))["operators"]
    return {operator["id"] for operator in operators if operator.get("renderGraph")} | {"WriteAttribute", "CurveLut"}


def instruction_names(entries) -> list[str]:
    names = {entry["op"]: f'"{GPU_PACK}/{entry["id"]}"' for entry in entries}
    return [names.get(number, '""') for number in range(entries[-1]["op"] + 1)]


def instruction_flags(entries) -> list[str]:
    flags = {entry["op"]: ir_flags(entry.get("flags", []), entry["id"]) for entry in entries}
    return [flags.get(number, "IrFlags.None") for number in range(entries[-1]["op"] + 1)]


def render_gpu_csharp() -> str:
    entries = parse_gpu(json.loads(SOURCE.read_text(encoding="utf-8")))
    lines = [
        "// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "using LiberaFx.Converter.Ir;",
        "",
        "namespace LiberaFx.Converter.Gpu;",
        "",
        "/// <summary>#291 GPU packet (LGPK) instruction opcodes, as the GPU interpreters dispatch on them",
        "/// (Core/include/liberafx/engine/Gpu/LbGpuInstructions.generated.h has the same numbers).</summary>",
        "public enum GpuInstructionOpcode : uint",
        "{",
    ]
    for entry in entries:
        if "comment" in entry:
            lines.append(f"    /// <summary>{entry['comment'].replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')}</summary>")
        lines.append(f"    {entry['id']} = {entry['op']},")
    lines += ["}", "",
              "/// <summary>#294: the pack the shipped operators belong to by name, the first number of other packs, and the",
              "/// hash of the table above (docs/design/shared-contracts.md 8.6).</summary>",
              "public static class GpuBuiltInPack",
              "{",
              f'    public const string Id = "{GPU_PACK}";',
              f"    public const uint Numbers = {GPU_PACK_NUMBERS};",
              f"    public const uint TableHash = 0x{gpu_table_hash()}u;",
              "",
              "    /// <summary>The full name of every instruction, by number; empty where there is none.</summary>",
              "    internal static readonly string[] InstructionNames =",
              "    [",
              *(f"        {name}," for name in instruction_names(entries)),
              "    ];",
              "",
              "    /// <summary>#395: what the passes know about every instruction, by number.</summary>",
              "    internal static readonly IrFlags[] InstructionFlags =",
              "    [",
              *(f"        {flags}," for flags in instruction_flags(entries)),
              "    ];",
              "}", ""]
    return "\n".join(lines)


def node_definitions() -> dict[str, dict]:
    """LIBERA FX's node definitions by kind."""
    nodes = [json.loads(path.read_text(encoding="utf-8-sig")) for path in sorted((ROOT / "Editor" / "Assets" / "Nodes").rglob("*.json"))]
    return {node["kind"]: node for node in nodes if isinstance(node, dict) and node.get("namespace") == "LiberaFx"}


def render_gpu_operators() -> str:
    gpu = json.loads(SOURCE.read_text(encoding="utf-8"))["gpuInstructions"]
    try:
        return gpu_operators.render_csharp(gpu, json.loads(GPU_OPERATORS.read_text(encoding="utf-8")), GPU_PACK,
                                           node_definitions())
    except gpu_operators.Problem as problem:
        raise SystemExit(str(problem)) from None


def scan_gpu_interpreters() -> list[str]:
    """Problems between the opcode table and the interpreter shaders: an unlisted number, or a listed opcode the particle
    interpreter does not handle. Every engine runs these sources, so this is also the list of what an engine can do (#392)."""
    entries = parse_gpu(json.loads(SOURCE.read_text(encoding="utf-8")))
    listed = {entry["op"]: entry["id"] for entry in entries}
    handled = set()  # by the particle interpreter: the only one that takes every instruction
    problems = []
    for relative in GPU_INTERPRETERS:
        particle = relative in GPU_PARTICLE_INTERPRETER
        for number, line in enumerate((ROOT / relative).read_text(encoding="utf-8").splitlines(), start=1):
            for match in OP_EQUALS.finditer(line):
                value = int(match.group(1))
                if particle:
                    handled.add(value)
                if value not in listed:
                    problems.append(f"{relative}:{number}: op == {value}u is not a GPU opcode in {SOURCE.name}")
            for match in OP_RANGE.finditer(line):
                low, high = int(match.group(1)), int(match.group(2))
                if particle:
                    handled.update(range(low, high + 1))
                for value in range(low, high + 1):
                    if value not in listed:
                        problems.append(f"{relative}:{number}: op {low}..{high} includes {value}, not a GPU opcode")
    for entry in entries:
        value, op_id = entry["op"], entry["id"]
        if entry.get("inPackets", True) and value not in handled:
            problems.append(f"GPU opcode {op_id} ({value}) is not handled by the particle interpreter")
    return problems


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it.
    Opens no file: the local CI selects in a folder that has little more than Tools."""
    files = [SOURCE, GPU_OPERATORS, TARGET, CSHARP_TARGET, GPU_TARGET, GPU_CSHARP_TARGET, GPU_OPERATORS_TARGET]
    return ["Tools/Write-VmOperations.py", "Tools/liberatools/gpu_operators.py", "Editor/Assets/Nodes/**/*.json",
            *(path.relative_to(ROOT).as_posix() for path in files), *GPU_INTERPRETERS]


def main() -> int:
    outputs = [(TARGET, render()), (CSHARP_TARGET, render_csharp()),
               (GPU_TARGET, render_gpu()), (GPU_CSHARP_TARGET, render_gpu_csharp()),
               (GPU_OPERATORS_TARGET, render_gpu_operators())]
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
