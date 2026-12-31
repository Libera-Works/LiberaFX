"""The key 'vela' of the GPU's operations in Editor/Assets/Vm/Operations.json: the function of Vela that calculates one (docs/design/foundation-2.md, section 3.6).

`render_csharp` checks the lines and gives Converter/Gpu/GpuVelaCalls.generated.cs, which Converter/Gpu/GpuVela.cs writes statements from. Used by Tools/Write-VmOperations.py."""
import json
import re

# What a call gives. 'same': the type of the instruction; 'bits': a uint4; 'none': no value.
RESULTS = ("float", "float2", "float3", "float4", "int", "uint", "bool", "same", "bits", "none")
# What it takes. 'whole': a Seed or Sample Index, which may be a calculated Float; 'id': a Particle ID, which may be one too.
OPERANDS = ("float", "float2", "float3", "float4", "int", "uint", "bool", "same", "bits", "whole", "id")
SETTINGS = ("aux", "integer", "immediate", "type")
LINE = re.compile(r"(\w+): (.+)")
PART = re.compile(r"\{([^{}]*)\}")
FUNCTION = re.compile(r"\b(Libera\w+)\s*\(")


class Problem(ValueError):
    """A line is wrong."""


def lines(entry: dict) -> list[str]:
    own = entry.get("gpu", {}).get("vela", [])
    return [own] if isinstance(own, str) else own


def check(entry: dict, functions: set[str]) -> None:
    for line in lines(entry):
        def fail(what: str):
            raise Problem(f"Operations.json: {entry['id']}, vela '{line}': {what}")
        match = LINE.fullmatch(line)
        if not match or match[1] not in RESULTS:
            fail(f"it begins with what the call gives, one of {', '.join(RESULTS)}, and ': '")
        inputs = len(entry["inputs"].split(", ")) if entry.get("inputs") else 0
        for part in PART.findall(match[2]):
            words = part.split(" ")
            if not (part in SETTINGS or len(words) == 2 and words[0] in OPERANDS and words[1] in "abcd"[:inputs] and len(words[1]) == 1):
                fail(f"{{{part}}} is neither a setting nor a type and one of its {inputs} inputs")
        for name in FUNCTION.findall(match[2]):
            if name not in functions:
                fail(f"no .lsl file has the function {name}")


def functions(folder) -> set[str]:
    """The functions of every portable source."""
    return {name for path in sorted(folder.rglob("*.lsl")) for name in re.findall(r"^\w+ (Libera\w+)\(", path.read_text(encoding="utf-8"), re.MULTILINE)}


def render_csharp(operations: list[dict], known: set[str], note: str) -> str:
    text = [note, "using LiberaFx.Converter.Ir;", "", "namespace LiberaFx.Converter.Gpu;", "",
            "/// <summary>The function of Vela that calculates an operation, as the catalogue names it. The interpreter calls the same one.</summary>",
            "internal static class GpuVelaCalls", "{",
            '    /// <summary>What the call gives, and the call (<see cref="GpuVela"/> picks one of several by the types). Empty: Vela is not written for it yet.</summary>',
            "    public static string[] Of(IrOp operation) => operation switch", "    {"]
    for entry in operations:
        check(entry, known)
        if own := lines(entry):
            text.append(f"        IrOp.{entry['id']} => [{', '.join(json.dumps(line) for line in own)}],")
    return "\n".join([*text, "        _ => []", "    };", "}", ""])
