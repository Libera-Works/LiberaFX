#!/usr/bin/env python3
"""Write the operation tables of every target from the one catalogue of Pyxis, Editor/Assets/Vm/Operations.json (docs/design/foundation-2.md, section 3.2):

- Converter/Ir/IrOperations.generated.cs: the operations and types of Pyxis;
- the CPU's VM (#144): Core/include/liberafx/engine/Vm/LbVmOperations.generated.h and Converter/Cpu/VmOperations.generated.cs, with the nodes that are
  an operation (#648, Tools/liberatools/vm_nodes.py);
- the GPU's packets (#291, docs/design/shared-contracts.md): Core/include/liberafx/engine/Gpu/LbGpuInstructions.generated.h, Converter/Gpu/GpuInstructionOpcode.generated.cs and
  the names for the interpreters, Core/Shared/Shaders/GpuShared/GpuOperations.generated.lsl;
- #318 the GPU operators of the built-in node pack, from Converter/Gpu.Nodes/operators.json and the numbers here: Converter/Gpu/GpuOperators.generated.cs
  (Tools/liberatools/gpu_operators.py). An operator missing in one of the two files is an error;
- the function of Vela that calculates an operation: Converter/Gpu/GpuVelaCalls.generated.cs (Tools/liberatools/vela_calls.py);
- pictures (procedural textures and materials): Core/include/liberafx/engine/Procedural/LbPixelOperations.generated.h, Converter/Cpu/PixelOperations.generated.cs and
  Core/Shared/Shaders/Procedural/PixelOperations.generated.lsl.

And a scan of the interpreters: they compare `op` with names only, and every operation in a packet or picture must be handled by one of them.

Run after editing Operations.json; --check writes nothing and fails when a table is out of date (ctest liberafx_vm_operations_generated runs it).
"""
import hashlib
import json
import pathlib
import re
import sys

from liberatools import gpu_operators, operation_names, vela_calls, vm_catalogue, vm_nodes

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Editor" / "Assets" / "Vm" / "Operations.json"
TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Vm" / "LbVmOperations.generated.h"
CSHARP_TARGET = ROOT / "Converter" / "Cpu" / "VmOperations.generated.cs"
GPU_TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Gpu" / "LbGpuInstructions.generated.h"
GPU_CSHARP_TARGET = ROOT / "Converter" / "Gpu" / "GpuInstructionOpcode.generated.cs"
NODES = ROOT / "Editor" / "Assets" / "Nodes"
GPU_OPERATORS = ROOT / "Converter" / "Gpu.Nodes" / "operators.json"
GPU_OPERATORS_TARGET = ROOT / "Converter" / "Gpu" / "GpuOperators.generated.cs"
VELA_TARGET = ROOT / "Converter" / "Gpu" / "GpuVelaCalls.generated.cs"
PORTABLE_SHADERS = ROOT / "Core" / "Shared" / "Shaders"
IR_TARGET = ROOT / "Converter" / "Ir" / "IrOperations.generated.cs"
PIXEL_TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Procedural" / "LbPixelOperations.generated.h"
PIXEL_CSHARP_TARGET = ROOT / "Converter" / "Cpu" / "PixelOperations.generated.cs"
GPU_SHADER_TARGET = ROOT / "Core" / "Shared" / "Shaders" / "GpuShared" / "GpuOperations.generated.lsl"
PIXEL_SHADER_TARGET = ROOT / "Core" / "Shared" / "Shaders" / "Procedural" / "PixelOperations.generated.lsl"
# The shaders that interpret LGPK instructions (WorldField.lsl has an `op` of its own: SDF combine modes).
GPU_INTERPRETERS = [
    "Core/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl",
    "Core/Shared/Shaders/GpuParticle/GpuParticle.lsl",
    "Core/Shared/Shaders/GpuRenderGraph/GpuRenderGraphEval.lsl",
    "Core/Shared/Shaders/GpuTopologyCustom/GpuTopologyCustom.lsl",
    "Core/Shared/Shaders/GpuTopologyRender/GpuTopologyRender.lsl",
]
GPU_PARTICLE_INTERPRETER = GPU_INTERPRETERS[:2]
PIXEL_INTERPRETER = "Core/Shared/Shaders/Procedural/PixelInterpreter.lsl"
# Core's checks of a packet name the operations of LbGpuInstructions.generated.h; a wrong name does not compile.
CORE_PACKET_READERS = ["Core/Source/Gpu/LbGpuPayloadPacket.cpp", "Core/Source/Gpu/LbGpuBatch.cpp"]
CORE_NUMBER = re.compile(r"\bop\s*(?:[=!]=|[<>]=?)\s*\d+u?\b")
CORE_RANGE = re.compile(r"\bop\s*>=\s*Op::(\w+)\s*&&\s*op\s*<=\s*Op::(\w+)")
GPU_NAME, PIXEL_NAME = "LIBERA_OP_", "LIBERA_STEP_"
# The one step that PixelInterpreter.lsl does not compare with: PixelScalar gives it for what is left.
PIXEL_FALL_THROUGH = "LessThan"
OP_EQUALS = re.compile(r"\bop\s*==\s*" + GPU_NAME + r"(\w+)")
OP_RANGE = re.compile(r"\bop\s*>=\s*" + GPU_NAME + r"(\w+)\s*&&\s*op\s*<=\s*" + GPU_NAME + r"(\w+)")
OP_NUMBER = re.compile(r"\bop\s*(?:[=!]=|[<>]=?|=)\s*\d+u?\b")
MAX_INPUTS, MAX_OUTPUTS = vm_catalogue.MAX_CPU_INPUTS, vm_catalogue.MAX_CPU_OUTPUTS
NOTE = "// Generated from Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT."


def shader_name(prefix: str, name: str) -> str:
    """ReadAttributeById -> LIBERA_OP_READ_ATTRIBUTE_BY_ID"""
    return prefix + re.sub(r"(?<=[a-z0-9])(?=[A-Z])|(?<=[A-Z])(?=[A-Z][a-z])", "_", name).upper()


def render(catalogue) -> str:
    types, operations, system = catalogue.cpu_types(), catalogue.table, [entry["id"] for entry in catalogue.system]
    lines = [
        NOTE,
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace liberafx::vm {",
        "",
        "enum class LbVmType : std::uint8_t {",
        "    None = 0,",
    ]
    for index, (name, _, _) in enumerate(types, start=1):
        lines.append(f"    {name} = {index},")
    lines += ["};", "",
              f"inline constexpr std::uint8_t kLbVmTypeCount = {len(types) + 1};",
              "inline constexpr std::uint8_t kLbVmTypeWords[kLbVmTypeCount] = {0, "
              + ", ".join(str(words) for _, words, _ in types) + "};",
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

    def type_list(names, size):
        items = [f"LbVmType::{name}" for name in names]
        items += ["LbVmType::None"] * (size - len(items))
        return "{" + ", ".join(items) + "}"

    for operation in operations:
        outputs = operation["cpuOutputs"]
        names = [f'"{name}"' for name, _ in operation["outputs"]] + ["nullptr"] * (MAX_OUTPUTS - len(outputs))
        offsets = operation["offsets"] + [0] * (MAX_OUTPUTS - len(outputs))
        lines.append(
            f'    {{"{operation["id"]}", "{operation["operation"]}", {len(operation["inputs"])}, '
            f'{type_list(operation["cpuInputs"], MAX_INPUTS)}, {len(outputs)}, {type_list(outputs, MAX_OUTPUTS)}, '
            f'{{{", ".join(str(offset) for offset in offsets)}}}, {{{", ".join(names)}}}, '
            f'{operation["inputWords"]}, {operation["resultWords"]}, true}},')
    lines += ["};", "", "} // namespace liberafx::vm", ""]
    return "\n".join(lines)


def ir_flags(names) -> str:
    return " | ".join(f"IrFlags.{name[0].upper()}{name[1:]}" for name in names) or "IrFlags.None"


def summary(text: str) -> str:
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def ir_operation(entry) -> str:
    return f"new(IrOp.{entry['op']}, {entry['number']}, {ir_flags(entry['flags'])})"


def render_csharp(catalogue, nodes, ahead) -> str:
    types, operations, system = catalogue.cpu_types(), catalogue.table, [entry["id"] for entry in catalogue.system]
    lines = [
        NOTE,
        "using LiberaFx.Converter.Ir;",
        "",
        "namespace LiberaFx.Converter.Cpu;",
        "",
        "/// <summary>VM value types, numbered as in the C++ LbVmType and the custom node ABI.</summary>",
        "public enum VmType : byte",
        "{",
        "    None = 0,",
    ]
    for index, (name, _, _) in enumerate(types, start=1):
        lines.append(f"    {name} = {index},")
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
              "public static partial class VmOperations",
              "{",
              f"    public const ushort FirstSystemOp = {len(operations) + 1};",
              "    public static readonly int[] TypeWords = [0, " + ", ".join(str(words) for _, words, _ in types) + "];",
              "",
              "    /// <summary>Indexed by <see cref=\"VmOp\"/>; only the table operations (1 .. FirstSystemOp - 1).</summary>",
              "    public static readonly VmOperationInfo[] Table =",
              "    [",
              '        new("None", "", [], [], [], [], 0, false),']

    def types_of(names):
        return "[" + ", ".join(f"VmType.{name}" for name in names) + "]"

    for operation in operations:
        names = "[" + ", ".join(f'"{name}"' for name, _ in operation["outputs"]) + "]"
        offsets = "[" + ", ".join(str(offset) for offset in operation["offsets"]) + "]"
        lines.append(
            f'        new("{operation["id"]}", "{operation["operation"]}", {types_of(operation["cpuInputs"])}, '
            f'{types_of(operation["cpuOutputs"])}, {offsets}, {names}, {operation["resultWords"]}, true),')
    reads_attribute = next(entry for entry in catalogue.operations if entry.get("cpu", {}).get("as") == "CallParameter")
    call = next(entry for entry in catalogue.system if entry["id"] == "CallParameter")
    lines += ["    ];", "",
              "    /// <summary>The operation of Pyxis that an instruction is, by <see cref=\"VmOp\"/>, the ones outside of the table too.</summary>",
              "    internal static readonly IrOperation[] Ir =",
              "    [",
              "        default,",
              *(f"        {ir_operation(entry)}," for entry in [*operations, *catalogue.system]),
              "    ];",
              "",
              f"    /// <summary>A <see cref=\"VmOp.CallParameter\"/> that reads an attribute of the particle.</summary>",
              f"    internal static readonly IrOperation {reads_attribute['id']} = "
              f"{ir_operation({'op': reads_attribute['id'], 'number': call['number'], 'flags': catalogue.flags(reads_attribute, 'cpu')})};",
              "",
              "    /// <summary>The types of the results in Pyxis, by <see cref=\"VmOp\"/>; only the table operations.</summary>",
              "    internal static readonly IrType[][] Results =",
              "    [",
              "        [],",
              *(f"        [{', '.join(f'IrType.{name}' for _, name in operation['outputs'])}]," for operation in operations),
              "    ];",
              "",
              "    /// <summary>The type of Pyxis that a value of the VM has where nothing says more, by <see cref=\"VmType\"/>.</summary>",
              f"    internal static readonly IrType[] IrTypes = [IrType.None, {', '.join(f'IrType.{name}' for _, _, name in types)}];",
              "}", *vm_nodes.render_csharp(nodes, ahead), ""]
    return "\n".join(lines)


# #294 (docs/design/shared-contracts.md 8.6): the pack the shipped operators belong to, by name, and its numbers.
GPU_PACK = "libera.nodes.gpu"
GPU_PACK_NUMBERS = 1024
GPU_INSTRUCTION_BYTES = 32
# Raise it when an instruction that exists changes its meaning, its operands or its place: every package must then be exported again. A new
# instruction does not count: a packet names the operators it uses, and an engine that lacks one says which (#395).
GPU_CONTRACT = 1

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


def render_gpu(catalogue) -> str:
    entries = catalogue.gpu
    lines = [
        NOTE,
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
        lines.append(f'    {{LbGpuInstruction::{entry["id"]}, "{entry["id"]}", "{entry["cpu"]}"}},')
    lines += ["};", "",
              "// The instructions of a Spawn or Update packet, without those of project packs.",
              "constexpr auto gpuInstructionInKernel(std::uint32_t op) noexcept -> bool",
              "{",
              "    switch (static_cast<LbGpuInstruction>(op)) {",
              *(f"    case LbGpuInstruction::{entry['id']}:" for entry in entries if entry["inPackets"] and entry["op"] != 0),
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
              *(f"    case LbGpuInstruction::{entry['id']}:" for entry in entries if entry["inPackets"] and entry["id"] in render_instructions()),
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


def instruction_operations(entries) -> list[str]:
    known = {entry["op"]: ir_operation({"op": entry["pyxis"], "number": entry["op"], "flags": entry["flags"]}) for entry in entries}
    return [known.get(number, "default") for number in range(entries[-1]["op"] + 1)]


def render_gpu_csharp(catalogue) -> str:
    entries = catalogue.gpu
    lines = [
        NOTE,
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
        if entry["comment"]:
            lines.append(f"    /// <summary>{summary(entry['comment'])}</summary>")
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
              "    /// <summary>The operation of Pyxis that every instruction is, by number.</summary>",
              "    internal static readonly IrOperation[] Instructions =",
              "    [",
              *(f"        {operation}," for operation in instruction_operations(entries)),
              "    ];",
              "",
              "    /// <summary>The type of Pyxis of every <see cref=\"GpuType\"/>.</summary>",
              f"    internal static readonly IrType[] Types = [{', '.join(gpu_types(catalogue))}];",
              "}", ""]
    return "\n".join(lines)


def gpu_types(catalogue) -> list[str]:
    numbers = {entry["gpu"]: f"IrType.{entry['id']}" for entry in catalogue.types if "gpu" in entry}
    return [numbers[number] for number in range(len(numbers))]


def render_ir(catalogue) -> str:
    """The operations and types of Pyxis, and what each operation reads and gives."""
    places = {target: [(entry, entry[target].get("name", entry["id"])) for entry in catalogue.operations if entry.get(target, {}).get("place")] for target in ("cpu", "picture")}
    lines = [NOTE, "namespace LiberaFx.Converter.Ir;", "", "/// <summary>The types of the values of Pyxis.</summary>", "public enum IrType : byte", "{", "    /// <summary>No value.</summary>", "    None = 0,"]
    lines += [f"    {entry['id']} = {index}," for index, entry in enumerate(catalogue.types, start=1)]
    lines += ["}", "", "/// <summary>The operations of Pyxis. A number here is no number of a package: each target has its own (<see cref=\"IrOperation.Number\"/>).</summary>",
              "public enum IrOp : ushort", "{", "    /// <summary>None of the catalogue: an operator of a project's node pack.</summary>", "    None = 0,"]
    for index, entry in enumerate(catalogue.operations, start=1):
        if "comment" in entry:
            lines.append(f"    /// <summary>{summary(entry['comment'])}</summary>")
        lines.append(f"    {entry['id']} = {index},")
    lines += ["}", "", "public static partial class IrCatalogue", "{",
              "    // By IrOp. The types that an input or the result may have; a family of them has several.",
              "    private static readonly Form[] Forms =", "    [", "        new(0, true, [], []),"]
    families = {name: f"Of{name}" for name in catalogue.families}

    def allowed(name: str) -> str:
        return families.get(name, f"[IrType.{name}]")

    for entry in catalogue.operations:
        inputs = catalogue.inputs(entry)
        least = sum(not mark for _, mark, _ in inputs)
        results = ", ".join(allowed(name) for _, _, name in catalogue.results(entry)) or "[]"
        lines.append(f"        new({least}, {'true' if any(mark == '...' for _, mark, _ in inputs) else 'false'}, [{', '.join(allowed(name) for _, _, name in inputs)}], {results}), // {entry['id']}")
    lines += ["    ];", ""]
    lines += [f"    private static IrType[] {name} => [{', '.join(f'IrType.{member}' for member in catalogue.families[family])}];" for family, name in families.items()]
    for target, title in (("cpu", "Cpu"), ("picture", "Picture")):
        lines += ["", f"    /// <summary>What stands in a program of this target and is no instruction of its package.</summary>", f"    public static class {title}", "    {"]
        lines += [f"        public static readonly IrOperation {name} = new(IrOp.{entry['id']}, IrOperation.NoNumber, {ir_flags(catalogue.flags(entry, target))});" for entry, name in places[target]]
        lines += ["    }"]
    lines += ["}", ""]
    return "\n".join(lines)


def render_shader_names(entries, prefix: str, key: str, number: str, title: str) -> str:
    return "\n".join([NOTE, *title.split("\n"), *(f"#define {shader_name(prefix, entry[key])} {entry[number]}u" for entry in entries), ""])


def wrapped(text: str, width: int = 140) -> list[str]:
    lines = [""]
    for word in text.split(" "):
        if lines[-1] and len(lines[-1]) + len(word) >= width:
            lines.append("")
        lines[-1] += (" " if lines[-1] else "") + word
    return lines


def render_pixel(catalogue) -> str:
    """The steps of a picture for Core. Those that have the GPU's number are named by it there."""
    lines = [NOTE, "#pragma once", "", "#include <cstdint>", "", "namespace liberafx::procedural {", ""]
    for name, first, last, title in (
            ("SharedPixelOperation", 0, vm_catalogue.SHARED_WITH_PICTURES, "The GPU's instructions (LbGpuInstructions.generated.h), on all four lanes."),
            ("FusedPixelOperation", vm_catalogue.SHARED_WITH_PICTURES, 1024, "Several of the shared operations in one step, on all four lanes. L limits a running result to +-65504 as the result of a separate step is,\nso one step gives the same bits as the separate steps.\nThe converter makes only PowerPositive (a Power node); packages from before #395 have the others too."),
            ("PixelOperation", 1024, 1 << 16, "The operations that only a picture has. A result of one number stands in all four lanes.")):
        entries = [entry for entry in catalogue.pictures if first <= entry["number"] < last]
        lines += [*(f"// {line}" for line in title.split("\n")), f"enum class {name} : std::uint32_t", "{"]
        for entry in entries:
            lines += [f"    // {line}" for line in wrapped(entry["comment"]) if line]
            lines.append(f"    {entry['id']} = {entry['number']},")
        lines += ["    End // not an operation: the first free number", "};", ""]
    lines += ["} // namespace liberafx::procedural", ""]
    return "\n".join(lines)


def render_pixel_csharp(catalogue, nodes) -> str:
    lines = [NOTE, "using LiberaFx.Converter.Ir;", "", "namespace LiberaFx.Converter.Cpu;", "",
             "/// <summary>What a step of a picture does (LbPixelOperations.generated.h). A number below 1000 is the GPU's instruction and means the same, on four lanes.</summary>",
             "internal enum PixelStepKind", "{"]
    for entry in catalogue.pictures:
        if entry["comment"]:
            lines.append(f"    /// <summary>{summary(entry['comment'])}</summary>")
        lines.append(f"    {entry['id']} = {entry['number']},")
    lines += ["}", "", "internal static class PixelOperations", "{", "    /// <summary>The operation of Pyxis that a step is.</summary>",
              "    public static IrOperation Of(PixelStepKind kind) => kind switch", "    {"]
    lines += [f"        PixelStepKind.{entry['id']} => {ir_operation(entry)}," for entry in catalogue.pictures]
    lines += ["        _ => throw new System.ArgumentOutOfRangeException(nameof(kind))", "    };", "",
              "    /// <summary>#648: the nodes that are exactly one step (\"nodes\" in the catalogue): the name of the row in ProceduralResourceSchema.PixelNames, the step, and the number of the pin for each operand.</summary>",
              "    public static readonly (string Row, PixelStepKind Step, int[] Inputs)[] Nodes =", "    ["]
    lines += [f'        ("{node["row"]}", PixelStepKind.{node["step"]}, [{", ".join(map(str, node["operands"]))}]),' for node in nodes]
    lines += ["    ];", "}", ""]
    return "\n".join(lines)


def render_gpu_operators(catalogue, definitions) -> str:
    found = gpu_operators.operators(catalogue.gpu_numbers(), json.loads(GPU_OPERATORS.read_text(encoding="utf-8")))
    return gpu_operators.render_csharp(found, GPU_PACK, vm_nodes.read(catalogue, definitions, "gpu", {item["id"]: item for item in found}))


def code_lines(relative: str) -> list[str]:
    """The lines of a source without comments: a name in a comment handles nothing."""
    text = (ROOT / relative).read_text(encoding="utf-8")
    text = re.sub(r"/\*.*?\*/", lambda match: "\n" * match.group().count("\n"), text, flags=re.S)
    return [re.sub(r"//.*", "", line) for line in text.splitlines()]


def scan_core(catalogue) -> list[str]:
    """The same in Core: no number in the place of a name, no gap in a range."""
    numbers = {entry["id"]: entry["op"] for entry in catalogue.gpu}
    problems = []
    for relative in CORE_PACKET_READERS:
        for number, line in enumerate(code_lines(relative), start=1):
            if CORE_NUMBER.search(line):
                problems.append(f"{relative}:{number}: an operation is a number here; its name is in {GPU_TARGET.name}")
            for low, high in CORE_RANGE.findall(line):
                if low in numbers and high in numbers and set(range(numbers[low], numbers[high] + 1)) - set(numbers.values()):
                    problems.append(f"{relative}:{number}: the numbers from {low} to {high} have a gap")
    return problems


def render_vela_calls(catalogue) -> str:
    try:
        return vela_calls.render_csharp(catalogue.operations, vela_calls.functions(PORTABLE_SHADERS), NOTE)
    except vela_calls.Problem as problem:
        raise SystemExit(str(problem)) from None


def scan_interpreters(catalogue) -> list[str]:
    """Problems between the catalogue and the interpreter shaders: a number where a name belongs, a name that no operation has, or an operation that the
    particle interpreter (the only one that takes every instruction) or the one of the pictures does not handle. Every engine runs these sources, so this is
    also the list of what an engine can do (#392)."""
    listed = {shader_name("", entry["pyxis"]): entry for entry in catalogue.gpu}
    order = {entry["op"]: name for name, entry in listed.items()}
    handled = set()
    problems = [problem for relative in [*GPU_INTERPRETERS, PIXEL_INTERPRETER] for problem in operation_names.problems(relative, (ROOT / relative).read_text(encoding="utf-8"))]
    for relative in [*GPU_INTERPRETERS, PIXEL_INTERPRETER]:
        for number, line in enumerate(code_lines(relative), start=1):
            if OP_NUMBER.search(line):
                problems.append(f"{relative}:{number}: an operation is a number here; its name is in the generated .lsl file")
            if relative == PIXEL_INTERPRETER:
                continue
            found = [match.group(1) for match in OP_EQUALS.finditer(line)]
            for match in OP_RANGE.finditer(line):
                if match.group(1) not in listed or match.group(2) not in listed:
                    problems.append(f"{relative}:{number}: a range of operations that {SOURCE.name} does not have")
                    continue
                low, high = (listed[match.group(index)]["op"] for index in (1, 2))
                if gap := [value for value in range(low, high + 1) if value not in order]:
                    problems.append(f"{relative}:{number}: the numbers from {match.group(1)} to {match.group(2)} have a gap at {gap[0]}")
                found += [order[value] for value in range(low, high + 1) if value in order]
            problems += [f"{relative}:{number}: {name} is no GPU operation in {SOURCE.name}" for name in found if name not in listed]
            if relative in GPU_PARTICLE_INTERPRETER:
                handled.update(found)
    problems += [f"GPU operation {entry['pyxis']} ({entry['op']}) is not handled by the particle interpreter" for name, entry in listed.items() if entry["inPackets"] and name not in handled]
    named = set(re.findall(PIXEL_NAME + r"(\w+)", "\n".join(code_lines(PIXEL_INTERPRETER))))
    steps = {shader_name("", entry["op"]): entry for entry in catalogue.pictures}
    problems += [f"{PIXEL_INTERPRETER}: {name} is no step of a picture in {SOURCE.name}" for name in sorted(named - steps.keys())]
    problems += [f"{entry['op']} ({entry['number']}) is not handled by {PIXEL_INTERPRETER}" for name, entry in steps.items() if name not in named and entry["op"] != PIXEL_FALL_THROUGH and not entry["atExport"]]
    problems += [f"{PIXEL_INTERPRETER}: {name} runs at export and never in an engine" for name, entry in steps.items() if name in named and entry["atExport"]]
    return problems


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it.
    Opens no file: the local CI selects in a folder that has little more than Tools."""
    files = [SOURCE, GPU_OPERATORS, TARGET, CSHARP_TARGET, GPU_TARGET, GPU_CSHARP_TARGET, GPU_OPERATORS_TARGET, IR_TARGET, PIXEL_TARGET, PIXEL_CSHARP_TARGET,
             GPU_SHADER_TARGET, PIXEL_SHADER_TARGET, VELA_TARGET]
    return ["Tools/Write-VmOperations.py", "Tools/liberatools/gpu_operators.py", "Tools/liberatools/vm_catalogue.py", "Tools/liberatools/vm_nodes.py", "Tools/liberatools/vela_calls.py",
            "Tools/liberatools/operation_names.py", "Core/Shared/Shaders/**/*.lsl", "Editor/Assets/Nodes/**/*.json",
            *(path.relative_to(ROOT).as_posix() for path in files), *GPU_INTERPRETERS, PIXEL_INTERPRETER, *CORE_PACKET_READERS]


def main() -> int:
    try:
        catalogue = vm_catalogue.load(SOURCE)
        definitions = vm_nodes.definitions(NODES)
        nodes = vm_nodes.read(catalogue, definitions)
        operators = render_gpu_operators(catalogue, definitions)
        vm_nodes.check_calls(catalogue, definitions)
        picture_nodes = vm_nodes.read(catalogue, definitions, "picture")
    except (vm_catalogue.Problem, gpu_operators.Problem) as problem:
        raise SystemExit(str(problem)) from None
    outputs = [(TARGET, render(catalogue)), (CSHARP_TARGET, render_csharp(catalogue, nodes, {definitions[name]["typeId"]: zero for name, zero in vm_nodes.ahead(catalogue, definitions).items()})), (GPU_TARGET, render_gpu(catalogue)), (GPU_CSHARP_TARGET, render_gpu_csharp(catalogue)),
               (GPU_OPERATORS_TARGET, operators), (IR_TARGET, render_ir(catalogue)), (PIXEL_TARGET, render_pixel(catalogue)),
               (PIXEL_CSHARP_TARGET, render_pixel_csharp(catalogue, picture_nodes)), (VELA_TARGET, render_vela_calls(catalogue)),
               (GPU_SHADER_TARGET, render_shader_names(catalogue.gpu, GPU_NAME, "pyxis", "op",
                "// The operations of a GPU packet (LGPK): `op` of an instruction. The numbers stand in packages. A range (op >= .. && op <= ..) needs numbers without a gap.")),
               (PIXEL_SHADER_TARGET, render_shader_names([entry for entry in catalogue.pictures if not entry["atExport"]], PIXEL_NAME, "op", "number",
                "// The steps of a picture (LbPixelOperations.generated.h): `op` of a step. The numbers stand in packages; those below 1000 are the GPU's instructions."))]
    problems = scan_interpreters(catalogue) + scan_core(catalogue)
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
