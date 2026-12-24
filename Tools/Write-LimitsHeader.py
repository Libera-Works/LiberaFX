#!/usr/bin/env python3
"""Write Core/include/liberafx/engine/Host/LbLimits.generated.h from Editor/Assets/Limits/Limits.json (#128, limits-and-costs.md).

The native runtime and the engines read limit ids, classes and the statistics counters from this header, so the data
lives in one JSON file. Run after editing Limits.json; --check fails when the header is out of date (the .NET --limits
suite runs it too).
"""
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Editor" / "Assets" / "Limits" / "Limits.json"
TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Host" / "LbLimits.generated.h"
CLASSES = ["temporary", "guard", "constraint"]


def text(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def render() -> str:
    data = json.loads(SOURCE.read_text(encoding="utf-8"))
    limits = data["limits"]
    counters = data["counters"]
    ids = [limit["id"] for limit in limits]
    lines = [
        "// Generated from Editor/Assets/Limits/Limits.json by Tools/Write-LimitsHeader.py. DO NOT EDIT.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace liberafx::limits {",
        "",
        "enum class LimitClass : std::uint8_t { Temporary = 0, Guard = 1, Constraint = 2 };",
        "",
        "struct LimitEntry final {",
        "    const char* id;",
        "    LimitClass limitClass;",
        "    const char* title;",
        "    const char* value;",
        "};",
        "",
        "struct CounterEntry final {",
        "    const char* id;",
        "    const char* kind;   // drop, truncation or skip",
        "    const char* limit;  // a LimitEntry id, empty when no limit causes it",
        "    const char* title;",
        "    bool engine;        // reported by the engine glue (SpawnableHost::addEngineCount)",
        "};",
        "",
        f"inline constexpr std::uint32_t kLbLimitCount = {len(limits)};",
        "inline constexpr LimitEntry kLbLimits[kLbLimitCount] = {",
    ]
    for limit in limits:
        klass = CLASSES.index(limit["class"])
        name = ["Temporary", "Guard", "Constraint"][klass]
        lines.append(f"    {{{text(limit['id'])}, LimitClass::{name}, {text(limit['title'])}, {text(limit['value'])}}},")
    lines += ["};", "", f"inline constexpr std::uint32_t kLbCounterCount = {len(counters)};",
              "inline constexpr CounterEntry kLbCounters[kLbCounterCount] = {"]
    for counter in counters:
        if counter["limit"] and counter["limit"] not in ids:
            raise SystemExit(f"counter {counter['id']} names unknown limit {counter['limit']}")
        engine = "true" if counter["source"] == "engine" else "false"
        lines.append(f"    {{{text(counter['id'])}, {text(counter['kind'])}, {text(counter['limit'])}, "
                     f"{text(counter['title'])}, {engine}}},")
    lines += ["};", "", "} // namespace liberafx::limits", ""]
    return "\n".join(lines)


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-LimitsHeader.py", *(path.relative_to(ROOT).as_posix() for path in (SOURCE, TARGET))]


def main() -> int:
    content = render()
    if "--check" in sys.argv:
        current = TARGET.read_text(encoding="utf-8") if TARGET.exists() else ""
        if current.replace("\r\n", "\n") != content:
            print(f"{TARGET} is out of date: run python Tools/Write-LimitsHeader.py", file=sys.stderr)
            return 1
        return 0
    TARGET.write_text(content, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
