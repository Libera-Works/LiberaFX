#!/usr/bin/env python3
"""Write the CPU's and the GPU's form of the rotations from their one source, Core/Shared/Vm/Rotations.lsl (#562):
Core/Source/Math/LbRotations.generated.h and Converter/Gpu/RotationFormulas.generated.cs.

The source says what a function may contain. Run this after editing it; --check writes nothing and fails when a generated file is old.
"""
import ast
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Core" / "Shared" / "Vm" / "Rotations.lsl"
CPU_TARGET = ROOT / "Core" / "Source" / "Math" / "LbRotations.generated.h"
GPU_TARGET = ROOT / "Converter" / "Gpu" / "RotationFormulas.generated.cs"
NOTE = "// Generated from Core/Shared/Vm/Rotations.lsl by Tools/Write-Rotations.py. DO NOT EDIT."

TYPES = {"bool": 0, "float": 1, "float3": 3, "float4": 4}
FUNCTION = re.compile(r"(float[34]?) LiberaRotation(\w+)\(([^)]*)\)")
LINE = re.compile(r"    (?:(bool|float[34]?) (\w+) =|return) (.+);")
NUMBER = re.compile(r"(?<![\w.])(\d+\.\d+)(?![\w.])")
SIGNS = {ast.Add: "Add", ast.Sub: "Sub", ast.Mult: "Mul", ast.Div: "Div", ast.Lt: "LessThan", ast.Gt: "GreaterThan"}
# The functions that both have, and the type of the result: 0 is the type of the first input. LbRotationMath.h has the CPU's.
CALLS = {"dot": ("Dot", 1), "cross": ("Cross", 3), "length": ("Length", 1), "sqrt": ("Sqrt", 1), "abs": ("Abs", 0), "saturate": ("Saturate", 0), "clamp": ("Clamp", 0),
         "LiberaFormulaNormalize": ("Normalize", 0), "LiberaMathSin": ("Sin", 1), "LiberaMathAtan2": ("FAtan2", 1)}
DEGREES = {"LiberaMathSinDegrees": "Sin", "LiberaMathCosDegrees": "Cos"}  # the GPU takes whole turns away first, which keeps a large angle precise


class Problem(Exception):
    pass


def parse(text: str) -> dict[str, dict]:
    functions, lines = {}, [line for line in text.splitlines() if line.strip() and not line.startswith("//")]
    while lines:
        head = FUNCTION.fullmatch(lines.pop(0))
        if not head or "}" not in lines:
            raise Problem("only functions `TYPE LiberaRotationNAME(...)` may stand here, with the braces on their own lines")
        end = lines.index("}")
        body, lines = lines[1:end], lines[end + 1:]
        steps = [LINE.fullmatch(line) for line in body]
        if not all(steps) or not steps or [step[1] is None for step in steps] != [False] * (len(steps) - 1) + [True]:
            raise Problem(f"{head[2]}: a line is not `TYPE NAME = VALUE;`, or the last one is not `return VALUE;`")
        inputs = [tuple(item.split(" ")) for item in head[3].split(", ")]
        functions[head[2]] = {"type": TYPES[head[1]], "inputs": [(name, TYPES[kind]) for kind, name in inputs], "head": head, "body": body,
                              "steps": [(TYPES[step[1]] if step[1] else TYPES[head[1]], step[2], step[3]) for step in steps]}
    return functions


class Instructions:
    """The instructions of one function: the inputs are 0, 1, ..., then come the steps, each after the ones that it reads."""

    def __init__(self, functions: dict[str, dict], name: str):
        self.functions, self.name, self.types, self.steps = functions, name, [], {}
        self.count = len(functions[name]["inputs"])
        self.types += [kind for _, kind in functions[name]["inputs"]]
        self.result = self.run(name, list(range(self.count)))

    def add(self, op: str, kind: int, inputs=(), value=(), lane: int | None = None) -> int:
        key = (op, kind, tuple(inputs), tuple(value), lane)
        if key not in self.steps:
            self.steps[key] = self.count + len(self.steps)
            self.types.append(kind)
        return self.steps[key]

    def run(self, name: str, inputs: list[int]) -> int:
        function = self.functions[name]
        values = dict(zip((item for item, _ in function["inputs"]), inputs))
        for kind, target, text in function["steps"]:
            parts = re.split(r" [?:] ", text)
            results = [self.value(ast.parse(part, mode="eval").body, values) for part in parts]
            result = results[0] if len(parts) == 1 else self.add("Select", self.types[results[1]], results)
            if len(parts) not in (1, 3) or self.types[result] != kind:
                raise Problem(f"{name}: {text}: the type is not the one of the line")
            values[target] = result
        return values[None]

    def wide(self, value: int, kind: int) -> int:
        if self.types[value] == kind or kind == 1:
            return value
        if self.types[value] != 1:
            raise Problem(f"{self.name}: two vectors of different length")
        return self.add("Compose", kind, [value] * kind)

    def value(self, node: ast.AST, values: dict) -> int:
        if isinstance(node, ast.Name) and node.id in values:
            return values[node.id]
        if (number := constant(node)) is not None:
            return self.add("Constant", 1, value=[number])
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub):
            inner = self.value(node.operand, values)
            return self.add("Sub", self.types[inner], [self.wide(self.add("Constant", 1, value=[0.0]), self.types[inner]), inner])
        if isinstance(node, ast.Attribute) and node.attr in ("x", "y", "z", "w"):
            return self.lane(self.value(node.value, values), "xyzw".index(node.attr))
        if isinstance(node, ast.BinOp) and type(node.op) in SIGNS:
            left, right = self.value(node.left, values), self.value(node.right, values)
            kind = max(self.types[left], self.types[right])
            return self.add(SIGNS[type(node.op)], kind, [self.wide(left, kind), self.wide(right, kind)])
        if isinstance(node, ast.Compare) and len(node.ops) == 1 and type(node.ops[0]) in SIGNS:
            return self.add(SIGNS[type(node.ops[0])], 0, [self.value(node.left, values), self.value(node.comparators[0], values)])
        if isinstance(node, ast.Call) and isinstance(node.func, ast.Name):
            return self.call(node.func.id, node.args, values)
        raise Problem(f"{self.name}: {ast.unparse(node)!r} is not in the language of the rotations")

    def lane(self, vector: int, lane: int) -> int:
        made = next((key for key, step in self.steps.items() if step == vector), None)
        return made[2][lane] if made and made[0] == "Compose" else self.add("Component", 1, [vector], lane=lane)

    def call(self, name: str, arguments: list[ast.AST], values: dict) -> int:
        if name in TYPES and all(constant(item) is not None for item in arguments):
            return self.add("Constant", TYPES[name], value=[constant(item) for item in arguments])
        inputs = [self.value(item, values) for item in arguments]
        kinds = [self.types[item] for item in inputs]
        if name in TYPES and kinds == [1] * TYPES[name]:
            return self.add("Compose", TYPES[name], inputs)
        if name in DEGREES and kinds == [1]:
            rest = self.add("Mod", 1, [inputs[0], self.add("Constant", 1, value=[360.0])])
            return self.add(DEGREES[name], 1, [self.add("Mul", 1, [rest, self.add("Constant", 1, value=[0.017453292519943295])])])
        if name in CALLS:
            return self.add(CALLS[name][0], CALLS[name][1] or kinds[0], inputs)
        own = self.functions.get(name.removeprefix("LiberaRotation"))
        if own is None or name.removeprefix("LiberaRotation") == self.name or kinds != [kind for _, kind in own["inputs"]]:
            raise Problem(f"{self.name}: no function {name} for these inputs")
        return self.run(name.removeprefix("LiberaRotation"), inputs)


def constant(node: ast.AST) -> float | None:
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub) and (inner := constant(node.operand)) is not None:
        return -inner
    return node.value if isinstance(node, ast.Constant) and isinstance(node.value, float) else None


def cpp(text: str) -> str:
    text = re.sub(r"\bfloat([34])\b", r"Real\1<Real>", text)
    return NUMBER.sub(r"Real(\1)", re.sub(r"\bfloat\b", "Real", text))


def render_cpu(functions: dict[str, dict]) -> str:
    lines = [NOTE, "#pragma once", "", '#include "LbRotationMath.h"', "", "namespace liberafx::math::rotations", "{"]
    for function in functions.values():
        lines += [f"template <typename Real> inline {cpp(function['head'][0])} noexcept", "{", *map(cpp, function["body"]), "}", ""]
    return "\n".join(lines + ["} // namespace liberafx::math::rotations", ""])


def render_gpu(functions: dict[str, dict]) -> str:
    kinds = {0: "Bool", 1: "Float", 3: "Float3", 4: "Float4"}
    lines = [NOTE, "namespace LiberaFx.Converter.Gpu;", "", "public static partial class RotationFormulas", "{",
             "    private static readonly Dictionary<string, (Step[] Steps, int Result)> ByName = new(StringComparer.Ordinal)", "    {"]
    for name in functions:
        made = Instructions(functions, name)
        lines.append(f'        ["{name}"] = ([')
        for (op, kind, inputs, value, lane), _ in made.steps.items():
            numbers = f", Value: [{', '.join(map(repr, value))}]" if value else ""
            lines.append(f"            new(GpuOp.{op}, GpuType.{kinds[kind]}, [{', '.join(map(str, inputs))}]{numbers}{'' if lane is None else f', Lane: {lane}'}),")
        lines.append(f"        ], {made.result}),")
    return "\n".join(lines + ["    };", "}", ""])


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-Rotations.py", *(path.relative_to(ROOT).as_posix() for path in (SOURCE, CPU_TARGET, GPU_TARGET))]


def main() -> int:
    try:
        functions = parse(SOURCE.read_text(encoding="utf-8"))
        files = (CPU_TARGET, render_cpu(functions)), (GPU_TARGET, render_gpu(functions))
    except Problem as problem:
        print(f"{SOURCE}: {problem}", file=sys.stderr)
        return 1
    old = False
    for target, content in files:
        if "--check" not in sys.argv:
            target.write_text(content, encoding="utf-8", newline="\n")
        elif not target.exists() or target.read_text(encoding="utf-8") != content:
            print(f"{target} is old: run python Tools/Write-Rotations.py", file=sys.stderr)
            old = True
    return 1 if old else 0


if __name__ == "__main__":
    sys.exit(main())
