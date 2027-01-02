#!/usr/bin/env python3
"""Write Core/include/liberafx/engine/Host/LbLimits.generated.h from Editor/Assets/Limits/Limits.json (#128, limits-and-costs.md).

The native runtime and the engines read limit ids, classes and the statistics counters from this header, so the data
lives in one JSON file. A limit with a "count" is also a number in shaders, C, C# and pages: COUNTS says where, and this writes
it there. After a new count run the shader generator as well. Run after editing Limits.json; --check fails when something is out
of date (the .NET --limits suite runs it too).
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = ROOT / "Editor" / "Assets" / "Limits" / "Limits.json"
TARGET = ROOT / "Core" / "include" / "liberafx" / "engine" / "Host" / "LbLimits.generated.h"
# The counts as the shader modules read them ("repeat" in a .shader.json).
SHADER_COUNTS = ROOT / "Core" / "Shared" / "Shaders" / "Counts.generated.json"
# Where a count is written in text by hand: the file, and a pattern whose one group is the number. It fits exactly once.
COUNTS = {
    "effect-gpu-memory": [
        ("Core/include/liberafx/engine/Host/LbEffectMemory.h", r"kLbEffectMemoryBytes = (\d+)ull \* 1024 \* 1024;"),
        ("docs/site/limits-and-costs.md", r"`effect-gpu-memory` \| real constraint \| (\d+) MiB"),
        ("docs/site/ja/limits-and-costs.md", r"`effect-gpu-memory` \| 本当の制約 \| \D*1 \D*GPU \D*(\d+) MiB"),
    ],
    "live-preview-size": [
        ("Core/include/liberafx/LivePreview.h", r"LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE = (\d+) \* 1024 \* 1024 \+ 48"),
        ("Core/include/liberafx/engine/Live/LbLivePreview.h", r"kLbMaxProgramBytes = (\d+)u \* 1024u \* 1024u;"),
        ("Editor/Services/Preview/CompiledPreviewProtocol.cs", r"MaxProgramBytes = (\d+) \* 1024 \* 1024;"),
        ("docs/site/limits-and-costs.md", r"`live-preview-size` \| real constraint \| (\d+) MiB"),
        ("docs/site/ja/limits-and-costs.md", r"`live-preview-size` \| 本当の制約 \| \D*1 \D*(\d+) MiB"),
    ],
    "material-textures": [
        ("Core/include/liberafx/renderer/Procedural.h", r"LIBERA_PIXEL_MAX_TEXTURES = (\d+)"),
        ("Plugins/Unity/Runtime/Procedural/LiberaFxProceduralNative.cs", r"MaxMaterialTextures = (\d+);"),
        ("docs/site/limits-and-costs.md", r"`material-textures` \| real constraint \| (\d+) "),
        ("docs/site/ja/limits-and-costs.md", r"`material-textures` \| 本当の制約 \| \D*(\d+) "),
        ("docs/site/procedural-resources.md", r"A material reads at most (\d+) different textures"),
        ("docs/site/ja/procedural-resources.md", r"1 つのマテリアルが読めるテクスチャは (\d+) 種類"),
    ],
}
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


def with_counts() -> dict[pathlib.Path, str]:
    """The files that hold a count, as they should be."""
    counts = {limit["id"]: limit["count"] for limit in json.loads(SOURCE.read_text(encoding="utf-8"))["limits"] if "count" in limit}
    if counts.keys() != COUNTS.keys():
        raise SystemExit(f"COUNTS does not say where these counts go: {sorted(counts.keys() ^ COUNTS.keys())}")
    for limit in json.loads(SOURCE.read_text(encoding="utf-8"))["limits"]:
        if "count" in limit and not all(re.search(rf"\b{limit['count']}\b", limit[text]) for text in ("value", "description")):
            raise SystemExit(f"{limit['id']}: its value and its description must name the count {limit['count']}")
    result = {SHADER_COUNTS: json.dumps(counts, indent=2) + "\n"}
    for limit, places in COUNTS.items():
        for name, pattern in places:
            path = ROOT / name
            content = result.get(path) or path.read_bytes().decode("utf-8")
            found = list(re.finditer(pattern, content))
            if len(found) != 1:
                raise SystemExit(f"{name}: {pattern!r} fits {len(found)} times, not once")
            start, end = found[0].span(1)
            result[path] = content[:start] + str(counts[limit]) + content[end:]
    return result


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-LimitsHeader.py", *(path.relative_to(ROOT).as_posix() for path in (SOURCE, TARGET, SHADER_COUNTS)),
            *(name for places in COUNTS.values() for name, _ in places)]


def main() -> int:
    files = {TARGET: render(), **with_counts()}
    old = [path for path, content in files.items()
           if not path.exists() or path.read_bytes().decode("utf-8").replace("\r\n", "\n") != content.replace("\r\n", "\n")]
    if "--check" in sys.argv:
        for path in old:
            print(f"{path} is out of date: run python Tools/Write-LimitsHeader.py", file=sys.stderr)
        return 1 if old else 0
    for path in old:
        path.write_bytes(files[path].encode("utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
