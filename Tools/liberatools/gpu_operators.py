"""The GPU operators of the built-in node pack (#318, docs/design/shared-contracts.md 8.2).

Converter/Gpu.Nodes/operators.json holds what a graph node of each operator has (inputs, defaults, type policy, names);
Editor/Assets/Vm/Operations.json holds the numbers. `operators` reads both, checks them against each other and fills in the
defaults; `render_csharp` writes Converter/Gpu/GpuOperators.generated.cs. Called by Tools/Write-VmOperations.py."""
import json
import math
import re

TYPES = {"Float": 1, "Int": 1, "UInt": 1, "Bool": 1, "Float2": 2, "Float3": 3, "Float4": 4, "Matrix": 16}
IDENTITY = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
IDENTIFIER = re.compile(r"[A-Za-z][A-Za-z0-9]*")
INSTRUCTION_OPERANDS = 4  # a, b, c, d of an LGPK instruction
OPERATOR_KEYS = {"id", "displayName", "dslName", "typePolicy", "inputs", "minInputs", "maxInputs", "growsTo", "outputs", "renderGraph", "renderNodes", "comment"}
INPUT_KEYS = {"id", "type", "default", "optional", "min", "max"}


class Problem(ValueError):
    """operators.json is wrong, or disagrees with Operations.json."""


def require(condition, message: str) -> None:
    if not condition:
        raise Problem(message)


def is_number(value) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def is_identifier(value) -> bool:
    return isinstance(value, str) and IDENTIFIER.fullmatch(value) is not None


def check_keys(entry, allowed: set, where: str) -> None:
    require(isinstance(entry, dict), f"{where}: an object is needed")
    unknown = sorted(entry.keys() - allowed)
    require(not unknown, f"{where}: unknown {', '.join(unknown)}")


def read_input(entry, where: str) -> dict:
    check_keys(entry, INPUT_KEYS, where)
    require(is_identifier(entry.get("id")), f"{where}: no valid id")
    where = f"{where} '{entry['id']}'"
    require(entry.get("type") in TYPES, f"{where}: unknown type {entry.get('type')}")
    width = TYPES[entry["type"]]
    value = entry.get("default", IDENTITY if entry["type"] == "Matrix" else 0)
    values = value if isinstance(value, list) else [value] * width
    require(len(values) == width and all(map(is_number, values)), f"{where}: default needs one number or {width}")
    low, high = entry.get("min"), entry.get("max")
    require(all(limit is None or is_number(limit) for limit in (low, high)), f"{where}: min and max are numbers")
    require(all((low is None or low <= item) and (high is None or item <= high) for item in values),
            f"{where}: the default is outside min..max")
    require(isinstance(entry.get("optional", False), bool), f"{where}: optional is true or false")
    return {"id": entry["id"], "type": entry["type"], "default": values, "optional": entry.get("optional", False),
            "min": low, "max": high}


def read_output(entry, where: str) -> dict:
    check_keys(entry, {"id", "type"}, where)
    require(is_identifier(entry.get("id")) and entry.get("type") in TYPES, f"{where}: an id and a known type are needed")
    return entry


def read_render_node(entry, where: str) -> dict:
    """A node of a GPU Render Graph that is this one operator: its kind, or { node, inputs } when the operator's inputs
    are not the node's input ports in their order."""
    entry = {"node": entry} if isinstance(entry, str) else entry
    check_keys(entry, {"node", "inputs"}, where)
    require(is_identifier(entry.get("node")), f"{where}: no valid node")
    ports = entry.get("inputs")
    require(ports is None or isinstance(ports, list) and all(map(is_identifier, ports)), f"{where}: inputs are the ids of input ports")
    return {"id": entry["node"], "inputs": ports}


def read_list(entry, name: str, read, where: str) -> list[dict]:
    items = entry.get(name, [])
    require(isinstance(items, list), f"{where}: {name} is a list")
    items = [read(item, f"{where}, {name}") for item in items]
    require(len({item["id"] for item in items}) == len(items), f"{where}: two {name} have one id")
    return items


def read_operator(entry) -> dict:
    require(isinstance(entry, dict) and is_identifier(entry.get("id")), f"operators.json: no valid id in {entry}")
    where = f"operators.json, {entry['id']}"
    check_keys(entry, OPERATOR_KEYS, where)
    require(is_identifier(entry.get("typePolicy")), f"{where}: no typePolicy")
    require("inputs" in entry, f"{where}: no inputs")
    inputs = read_list(entry, "inputs", read_input, where)
    grows = entry.get("growsTo")
    if grows is not None:
        require("minInputs" not in entry and "maxInputs" not in entry, f"{where}: growsTo already says minInputs and maxInputs")
        entry = {**entry, "minInputs": len(inputs)}
        name = re.fullmatch(r"(.*?)(\d+)", inputs[-1]["id"]) if inputs else None
        require(isinstance(grows, int) and grows > len(inputs) and name, f"{where}: growsTo needs more inputs than listed, and a last id with a number")
        inputs += [{**inputs[-1], "id": f"{name[1]}{int(name[2]) + index}"} for index in range(1, grows - len(inputs) + 1)]
    low, high = entry.get("minInputs", len(inputs)), entry.get("maxInputs", len(inputs))
    require(isinstance(low, int) and isinstance(high, int) and 0 <= low <= high and high >= len(inputs),
            f"{where}: minInputs {low} and maxInputs {high} do not fit {len(inputs)} inputs")
    for name in ("displayName", "dslName", "comment"):
        require(isinstance(entry.get(name, "-"), str) and entry.get(name, "-"), f"{where}: {name} is a text")
    render_graph = entry.get("renderGraph", False)
    require(isinstance(render_graph, bool), f"{where}: renderGraph is true or false")
    require(render_graph or not entry.get("renderNodes"), f"{where}: renderNodes need renderGraph")
    return {"id": entry["id"], "displayName": entry.get("displayName", entry["id"]),
            "dslName": entry.get("dslName", entry["id"].lower()), "typePolicy": entry["typePolicy"], "inputs": inputs,
            "minInputs": low, "maxInputs": high, "grows": grows is not None, "outputs": read_list(entry, "outputs", read_output, where),
            "renderGraph": render_graph, "renderNodes": read_list(entry, "renderNodes", read_render_node, where),
            "comment": entry.get("comment", "")}


def numbers(gpu: dict) -> tuple[dict[str, int], set[str]]:
    """The number of every operator in Operations.json, and the ids of those that are an instruction."""
    instructions = {entry["id"]: entry["op"] for entry in gpu["opcodes"] if entry.get("operator", True)}
    replaced = {entry["id"]: entry["op"] for entry in gpu["withoutInstruction"]}
    taken = [(entry["op"], entry["id"]) for entry in [*gpu["opcodes"], *gpu["withoutInstruction"]]]
    for index in (0, 1):
        values = [pair[index] for pair in taken]
        for value in values:
            require(values.count(value) == 1, f"Operations.json: {value} is in gpuInstructions twice")
    return instructions | replaced, set(instructions)


def operators(gpu: dict, pack: dict) -> list[dict]:
    """The operators in the order of operators.json, with their numbers. Raises Problem when the two files disagree."""
    require(pack.get("schemaVersion") == 1 and isinstance(pack.get("operators"), list),
            "operators.json: schemaVersion 1 and a list of operators are needed")
    known, instructions = numbers(gpu)
    found = [read_operator(entry) for entry in pack["operators"]]
    for key in ("id", "dslName"):
        values = [item[key] for item in found]
        for value in values:
            require(values.count(value) == 1, f"operators.json: two operators have the {key} {value}")
    missing = sorted(known.keys() - {item["id"] for item in found})
    require(not missing, f"operators.json has no {', '.join(missing)}, which Operations.json numbers")
    for item in found:
        require(item["id"] in known, f"operators.json has {item['id']}, which has no number in Operations.json "
                                     "(gpuInstructions: opcodes, or withoutInstruction)")
        item["op"] = known[item["id"]]
        require(item["id"] not in instructions or item["maxInputs"] <= INSTRUCTION_OPERANDS,
                f"operators.json, {item['id']}: {item['maxInputs']} inputs, but an instruction has {INSTRUCTION_OPERANDS} operands")
    return found


def render_nodes(found: list[dict], definitions: dict[str, dict]) -> list[tuple[str, str, list[str]]]:
    """Node kind, operator and input ports of every render node, checked against the node definitions (by kind)."""
    result = []
    for item in found:
        for entry in item["renderNodes"]:
            where = f"operators.json, {item['id']}, renderNodes, {entry['id']}"
            node = definitions.get(entry["id"])
            require(node is not None, f"{where}: Editor/Assets/Nodes has no such node")
            ports = [port["id"] for port in node.get("inputPorts", [])]
            inputs = ports if entry["inputs"] is None else entry["inputs"]
            require(set(inputs) <= set(ports), f"{where}: the node's input ports are {', '.join(ports)}")
            require(item["minInputs"] <= len(inputs) <= item["maxInputs"], f"{where}: {len(inputs)} inputs do not fit the operator")
            require(entry["id"] not in [kind for kind, _, _ in result], f"{where}: the node has two operators")
            result.append((entry["id"], item["id"], inputs))
    return result


def text(value: str) -> str:
    return json.dumps(value, ensure_ascii=False)


def summary(value: str) -> str:
    return value.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def render_input(item: dict) -> str:
    values = item["default"]
    same = values == [values[0]] * len(values)
    result = f'In("{item["id"]}", GpuType.{item["type"]}, '
    result += f"{values[0]}" if same else "[" + ", ".join(map(str, values)) + "]"
    if item["optional"]:
        result += ", optional: true"
    for name in ("min", "max"):
        if item[name] is not None:
            result += f", {name}: {item[name]}"
    return result + ")"


def render_outputs(item: dict) -> str:
    return ", ".join(f'new("{output["id"]}", GpuType.{output["type"]})' for output in item["outputs"])


def render_csharp(gpu: dict, pack: dict, pack_id: str, definitions: dict[str, dict]) -> str:
    found = operators(gpu, pack)
    lines = [
        "// Generated from Converter/Gpu.Nodes/operators.json and Editor/Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.",
        "namespace LiberaFx.Converter.Gpu;",
        "",
        "/// <summary>The operators of a GPU graph. One that becomes one packet instruction has its number",
        "/// (<see cref=\"GpuInstructionOpcode\"/>); the converter replaces the others before packets.</summary>",
        "public enum GpuOp",
        "{",
    ]
    for item in sorted(found, key=lambda item: item["op"]):
        if item["comment"]:
            lines.append(f"    /// <summary>{summary(item['comment'])}</summary>")
        lines.append(f"    {item['id']} = {item['op']},")
    lines += ["}", "",
              "public static partial class GpuOperationRegistry",
              "{",
              "    // In the order of operators.json, which the editor's palette shows.",
              "    private static GpuOperationDescriptor[] BuiltIn() =>",
              "    ["]
    for item in found:
        # Several outputs: a function of their own, so the few users of the list alone do not build all descriptors.
        outputs = f'{item["id"]}Outputs()' if len(item["outputs"]) > 1 else f'[{render_outputs(item)}]'
        lines.append(f'        Op(GpuOp.{item["id"]}, "{pack_id}/{item["id"]}", {text(item["displayName"])}, {text(item["dslName"])}, '
                     f'{item["minInputs"]}, {item["maxInputs"]}, TypePolicy.{item["typePolicy"]},')
        inputs = [render_input(entry) for entry in item["inputs"]]
        lines.append(f'            [{", ".join(inputs)}], {outputs}{", grows: true" if item["grows"] else ""}),')
    lines.append("    ];")
    for item in found:
        if len(item["outputs"]) > 1:
            lines.append(f'    private static GpuOutputDescriptor[] {item["id"]}Outputs() => [{render_outputs(item)}];')
    lines += ["",
              "    /// <summary>Whether a GPU Render Graph may use the operator. Without the descriptors: every sprite asks.</summary>",
              "    public static bool InRenderGraph(GpuOp op) => op is",
              " or\n".join(f"        GpuOp.{item['id']}" for item in sorted(found, key=lambda item: item["op"]) if item["renderGraph"]) + ";",
              "",
              "    /// <summary>The nodes of a GPU Render Graph that are one operator: kind, operator, the input ports it takes.</summary>",
              "    public static (string Node, GpuOp Op, string[] Inputs)[] RenderNodes() =>",
              "    ["]
    for kind, name, inputs in render_nodes(found, definitions):
        lines.append(f'        ("{kind}", GpuOp.{name}, [{", ".join(map(text, inputs))}]),')
    lines += ["    ];", "}", ""]
    return "\n".join(lines)
