#!/usr/bin/env python3
"""Write what Core and the Unity plugin know about Core/Shared/PostProcess/Modules.json (#526).

Core reads the modules, their Output Properties and how they combine from LbPostProcessModules.generated.h, the plugin for Unity the names
that its materials read from LiberaFxPostProcessModules.generated.cs; the editor and the compiler read the JSON.
Run after editing Modules.json; --check fails when a file is out of date.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Core" / "Shared" / "PostProcess" / "Modules.json"
TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Renderer" / "LbPostProcessModules.generated.h"
UNITY = ROOT / "Plugins" / "Unity" / "Runtime" / "PostProcess" / "LiberaFxPostProcessModules.generated.cs"
PREFIX = "PostProcess."
# Numbers that a value takes in an entry, and lanes of its Output Property.
WIDTHS = {"Float": (1, 1), "Bool": (1, 1), "Color": (3, 4), "WorldPosition": (2, 3)}
VALUES = 8


def number(value: float) -> str:
    return repr(float(value)) + "f"


def read() -> dict:
    return json.loads(re.sub(r"^\s*//.*$", "", SOURCE.read_text(encoding="utf-8"), flags=re.MULTILINE))


def unity() -> str:
    modules = read()["modules"]
    rows = []
    for module in modules:
        first = 0
        for parameter in module["parameters"]:
            if parameter.get("point"):
                continue
            count = WIDTHS[parameter["type"]][0]
            rows.append(f"            new Value(LiberaFxPostProcessModule.{module['name']}, \"_Libera{module['name']}{parameter['name']}\", {first}, {count}),")
            first += count
    return "\n".join([
        "// Generated from Core/Shared/PostProcess/Modules.json by Tools/Write-PostProcessModules.py. DO NOT EDIT.",
        "namespace LiberaFx.Unity",
        "{",
        "    /// <summary>One change of the screen that effects can ask for, and one material of the engine's post process.</summary>",
        "    public enum LiberaFxPostProcessModule",
        "    {",
        "        None = 0,",
        *(f"        {module['name']} = {module['number']}," for module in modules),
        "    }",
        "",
        "    internal static partial class LiberaFxPostProcessValues",
        "    {",
        f"        internal const int Modules = {len(modules)};",
        "        // What a material reads: Count numbers of the module's values from First on.",
        "        internal static readonly Value[] Table =",
        "        {",
        *rows,
        "        };",
        "    }",
        "}",
        ""])


def render() -> str:
    data = read()
    modules, effect = data["modules"], data["effect"]
    if [module["number"] for module in modules] != list(range(1, len(modules) + 1)):
        raise SystemExit("Modules.json: the numbers of the modules count up from 1 without a gap.")
    lines = [
        "// Generated from Core/Shared/PostProcess/Modules.json by Tools/Write-PostProcessModules.py. DO NOT EDIT.",
        "#pragma once",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace liberafx::post_process",
        "{",
        "enum class Module : std::uint32_t",
        "{",
        *(f"    {module['name']} = {module['number']}," for module in modules),
        "};",
        f"inline constexpr std::uint32_t kLbModules = {len(modules)};",
        f"inline constexpr std::size_t kLbModuleValues = {VALUES};",
        "",
        "enum class PropertyType : std::uint8_t { Float, Bool, Color, WorldPosition };",
        "enum class Combine : std::uint8_t { Max, Sum, Average };",
        "",
        "// An Output Property that belongs to a module: its values begin at `first` in the module's entry.",
        "struct ModuleProperty final",
        "{",
        "    const char *name;",
        "    Module module;",
        "    PropertyType type;",
        "    Combine combine;",
        "    std::uint8_t first, count; // in the entry",
        "    std::uint8_t width;        // of the Output Property",
        "    float low, high;",
        "};",
        "",
    ]
    rows, points = [], []
    for module in modules:
        first = 0
        for index, parameter in enumerate(module["parameters"]):
            if parameter.get("point"):
                if parameter["type"] not in ("Float", "Bool"):
                    raise SystemExit(f"Modules.json: {module['name']}.{parameter['name']}: a point's value is a number or a truth value.")
                low, high = parameter["range"]
                points.append((parameter["name"], f"    {{\"{PREFIX}{module['name']}.{parameter['name']}\", PropertyType::{parameter['type']}, "
                                                  f"{number(low)}, {number(high)}, {number(parameter['default'])}}},"))
                continue
            count, width = WIDTHS[parameter["type"]]
            combine = parameter["combine"].capitalize()
            if (combine == "Average") != (parameter["type"] == "WorldPosition") or (combine == "Average" and index == 0):
                raise SystemExit(f"Modules.json: {module['name']}.{parameter['name']}: a place is an average, and only a place, behind the value that weighs it.")
            low, high = parameter["range"]
            rows.append(f"    {{\"{PREFIX}{module['name']}.{parameter['name']}\", Module::{module['name']}, PropertyType::{parameter['type']}, "
                        f"Combine::{combine}, {first}, {count}, {width}, {number(low)}, {number(high)}}},")
            first += count
        if first > VALUES:
            raise SystemExit(f"Modules.json: {module['name']} has more than {VALUES} values.")
    lines += [f"inline constexpr std::size_t kLbModuleProperties = {len(rows)};",
              "inline constexpr ModuleProperty kLbModulePropertyTable[kLbModuleProperties] = {", *rows, "};", "",
              "// The values of each place of the radial blur (LbRadialBlur.h). They are not in the module's entry.",
              "enum class PointValue : std::uint8_t { " + ", ".join(name for name, _ in points) + " };",
              "struct PointProperty final { const char *name; PropertyType type; float low, high, without; };",
              f"inline constexpr std::size_t kLbPointValues = {len(points)};",
              "inline constexpr PointProperty kLbPointPropertyTable[kLbPointValues] = {", *(row for _, row in points), "};", "",
              "// The values about the whole effect.",
              "enum class EffectValue : std::uint8_t { " + ", ".join(item["name"] for item in effect) + " };",
              "struct EffectProperty final { const char *name; PropertyType type; double without; };",
              f"inline constexpr std::size_t kLbEffectProperties = {len(effect)};",
              "inline constexpr EffectProperty kLbEffectPropertyTable[kLbEffectProperties] = {",
              *(f"    {{\"{PREFIX}{item['name']}\", PropertyType::{item['type']}, {float(item['default'])}}}," for item in effect),
              "};", "} // namespace liberafx::post_process", ""]
    return "\n".join(lines)


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-PostProcessModules.py", *(path.relative_to(ROOT).as_posix() for path in (SOURCE, TARGET, UNITY))]


def main() -> int:
    for path, content in ((TARGET, render()), (UNITY, unity())):
        if "--check" not in sys.argv:
            path.write_text(content, encoding="utf-8", newline="\n")
        elif not path.exists() or path.read_text(encoding="utf-8").replace("\r\n", "\n") != content:
            print(f"{path} is out of date: run python Tools/Write-PostProcessModules.py", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
