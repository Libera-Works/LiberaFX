"""Write docs/design/feature-graph.md from Tools/test-features.json and the registration of the native tests (Core/tests/cmake).

The feature graph lists LIBERA FX's features, what each depends on, the files it owns and the tests that
cover it. Tools/Select-Tests.py uses the same data to pick tests; this script draws it for programmers.

Usage (from the repository root):
    python Tools/Write-FeatureGraph.py          write the page
    python Tools/Write-FeatureGraph.py --check  fail if the page is out of date or the data is inconsistent
"""

import json
import sys
from pathlib import Path

from liberatools import native_tests
from liberatools.questions import ENGINE_KINDS, question_count, with_questions

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "Tools" / "test-features.json"
NATIVE_TESTS = ROOT / native_tests.FOLDER
PAGE = ROOT / "docs" / "design" / "feature-graph.md"
KINDS = [("dotnet", ".NET"), ("ctest", "ctest"), ("unreal", "Unreal"), ("godot", "Godot"), ("unity", "Unity")]
TRANSLATIONS = ROOT / "Editor" / "Assets" / "Translations"


def problems(data):
    """Consistency errors in the data: unknown groups or dependencies, cycles, smoke tests not in tests."""
    errors = []
    groups = {group["id"] for group in data.get("groups", [])}
    features = {feature["id"]: feature for feature in data["features"]}
    if len(features) != len(data["features"]):
        errors.append("duplicate feature ids")
    for feature in data["features"]:
        if feature.get("group") not in groups:
            errors.append(f"{feature['id']}: unknown group {feature.get('group')}")
        for dependency in feature.get("dependsOn", []):
            if dependency not in features:
                errors.append(f"{feature['id']}: unknown dependency {dependency}")
        tests = feature.get("tests", {})
        for kind, names in feature.get("smoke", {}).items():
            missing = set(names) - set(tests.get(kind, []))
            if missing:
                errors.append(f"{feature['id']}: smoke {kind} not in tests: {sorted(missing)}")
        ui = feature.get("ui", [])
        extra = set(ui) - set(tests.get("dotnet", []))
        if extra:
            errors.append(f"{feature['id']}: ui tests not in tests.dotnet: {sorted(extra)}")
    known = set()
    for feature in data["features"]:
        known.update(feature.get("tests", {}).get("dotnet", []))
    for item in data.get("unassigned", []):
        if item["kind"] == "dotnet":
            known.add(item["name"])
    for view in data.get("views", []):
        unknown = set(view["tests"]) - known
        if unknown:
            errors.append(f"views {view['paths'][0]}: unknown .NET switches {sorted(unknown)}")
        if not view["tests"]:
            errors.append(f"views {view['paths'][0]}: no tests (list the closest tests and set driven to false)")
    unknown = set(data.get("sharedStyles", {}).get("tests", [])) - known
    if unknown:
        errors.append(f"sharedStyles: unknown .NET switches {sorted(unknown)}")
    translations = data.get("translations", {})
    for prefix, owner in translations.items():
        if owner not in features:
            errors.append(f"translations {prefix}: unknown feature {owner}")
    if TRANSLATIONS.is_dir():
        prefixes = {path.name.split(".")[0] for path in TRANSLATIONS.glob("*.json")}
        for prefix in sorted(prefixes - set(translations)):
            errors.append(f"translations: no feature for Editor/Assets/Translations/{prefix}.*.json")
        for prefix in sorted(set(translations) - prefixes):
            errors.append(f"translations: {prefix} has no files")
    state = {}

    def visit(identifier, trail):
        if state.get(identifier) == "done":
            return
        if state.get(identifier) == "open":
            errors.append("dependency cycle: " + " -> ".join(trail + [identifier]))
            return
        state[identifier] = "open"
        for dependency in features[identifier].get("dependsOn", []):
            if dependency in features:
                visit(dependency, trail + [identifier])
        state[identifier] = "done"

    for identifier in features:
        visit(identifier, [])
    return errors


def node(identifier):
    return identifier.replace("-", "_")


def questions_table(feature):
    """What the engines are asked about the feature: one row for each question."""
    rows = []
    for name, question in feature.get("questions", {}).items():
        smoke = " (smoke)" if name in feature.get("smokeQuestions", []) else ""
        if not question:
            rows.append(f"| `{name}`{smoke} | the same test | the same test | the same test | [Tests/Engines/{name}.py](../../Tests/Engines/{name}.py) |")
            continue
        cells = [", ".join(f"`{test.split('.Editor.')[-1]}`" for test in question.get(kind, []))
                 or (f"no such feature: {why}" if (why := question.get("without", {}).get(kind)) else f"**not asked yet**: {question['open'][kind]}")
                 for kind in ENGINE_KINDS]
        why = f"by hand: {question['byHand']}" if "byHand" in question else "**still to be shared**"
        rows.append(f"| `{name}`{smoke} | {' | '.join(cells)} | {why} |")
    lines = ["", "| Asked in the engines | Godot | Unity | Unreal | Written |", "| --- | --- | --- | --- | --- |", *rows] if rows else []
    if others := feature.get("alsoAsks"):
        lines += ["", "Also asks: " + ", ".join(f"`{name}`" + (" (smoke)" if name in feature.get("smokeQuestions", []) else "") for name in others)]
    return lines


def render(data):
    features = data["features"]
    groups = data.get("groups", [])
    dependents = {feature["id"]: [] for feature in features}
    for feature in features:
        for dependency in feature.get("dependsOn", []):
            dependents.setdefault(dependency, []).append(feature["id"])
    lines = [
        "# Feature graph",
        "",
        "<!-- Generated by Tools/Write-FeatureGraph.py from Tools/test-features.json and Core/tests/cmake. Do not edit by hand. -->",
        "",
        "LIBERA FX's features, what each one builds on, and the tests that cover it. An arrow points from a",
        "feature to a feature it depends on. `Tools/Select-Tests.py` reads the same data and picks tests by",
        "the layer of each changed file:",
        "",
        "| File layer | Files | Tests selected |",
        "| --- | --- | --- |",
        "| ui | " + ", ".join(f"`{g}`" for g in data.get("layers", {}).get("ui", [])) + " | Only the UI tests that drive the changed view (see Views below); no ctest, no engine tests, no dependents. Shared styles run a few representative UI suites. |",
        "| editor | " + ", ".join(f"`{g}`" for g in data.get("layers", {}).get("editor", [])) + " | The .NET tests of the owning features and the .NET smoke tests of their dependents. |",
        "| tests | " + ", ".join(f"`{g}`" for g in data.get("layers", {}).get("tests", [])) + " | All tests of the owning features and the .NET switches that call a class of the file; no dependents. |",
        "| compiler, runtime | everything else | All tests of the owning features and the smoke tests of every feature that depends on them (directly or through others). |",
        "",
        "Tests have layers too: **ui** (the .NET switches that drive the feature's views), **logic** (the other",
        ".NET switches), **native** (ctest) and **engine** (Unreal, Godot, Unity).",
        "",
        "Every tracked file under " + ", ".join(f"`{g}`" for g in data.get("ownership", {}).get("required", [])) +
        " must belong to a feature (`Select-Tests.py --check` fails otherwise). Files shared by every feature, such as the C ABI,",
        "the draw description, frame inputs, JSON and the engine plugin manifests, are listed instead under",
        "`ownership.everything` and run every test (" + str(len(data.get("ownership", {}).get("everything", []))) + " entries).",
        "",
        "To add a feature, add it to `Tools/test-features.json` with its files, dependencies and tests, then",
        "run `python Tools/Write-FeatureGraph.py`.",
        "",
        "What the engines are asked is a table in each feature: a question is written once and every engine plays it, or it says why not",
        "([engine-tests.md](engine-tests.md)). " + question_count(data),
        "",
        "```mermaid",
        "flowchart LR",
    ]
    for group in groups:
        members = [feature for feature in features if feature.get("group") == group["id"]]
        if not members:
            continue
        lines.append(f"  subgraph {node(group['id'])}_group [\"{group['title']}\"]")
        for feature in members:
            lines.append(f"    {node(feature['id'])}[\"{feature['title']}\"]")
        lines.append("  end")
    for feature in features:
        for dependency in feature.get("dependsOn", []):
            lines.append(f"  {node(feature['id'])} --> {node(dependency)}")
    lines += ["```", "", "## Features", ""]
    for group in groups:
        members = [feature for feature in features if feature.get("group") == group["id"]]
        if not members:
            continue
        lines += [f"### {group['title']}", ""]
        for feature in members:
            lines += [f"#### {feature['title']} (`{feature['id']}`)", ""]
            if feature.get("summary"):
                lines += [feature["summary"], ""]
            depends = ", ".join(f"`{item}`" for item in feature.get("dependsOn", [])) or "nothing"
            used = ", ".join(f"`{item}`" for item in sorted(dependents.get(feature["id"], []))) or "nothing"
            lines += [f"- Depends on: {depends}", f"- Used by: {used}"]
            paths = feature.get("paths", [])
            if paths:
                lines.append("- Files: " + ", ".join(f"`{path}`" for path in paths))
            tests = feature.get("tests", {})
            smoke = feature.get("smoke", {})
            ui = feature.get("ui", [])
            translated = sorted(prefix for prefix, owner in data.get("translations", {}).items() if owner == feature["id"])
            if translated:
                lines.append("- Translations: " + ", ".join(f"`{prefix}.*`" for prefix in translated))
            rows = []
            for layer, kind, title in [("UI", "dotnet", ".NET"), ("Logic", "dotnet", ".NET"), ("Native", "ctest", "ctest")]:
                names = tests.get(kind, [])
                if layer == "UI":
                    names = [name for name in names if name in ui]
                elif layer == "Logic":
                    names = [name for name in names if name not in ui]
                if names:
                    shown = [f"`{name}`" + (" (smoke)" if name in smoke.get(kind, []) else "") for name in names]
                    rows.append(f"| {layer} | {title} | {', '.join(shown)} |")
            asked = questions_table(feature)
            if rows:
                lines += ["", "| Layer | Kind | Tests |", "| --- | --- | --- |"] + rows
            elif not asked:
                lines += ["- Tests: none yet"]
            lines += [*asked, ""]
    views = data.get("views", [])
    styles = data.get("sharedStyles", {})
    lines += ["## Views and shared styles", "",
              "A changed view runs only the tests below (a view not listed here uses the UI tests of the feature that owns its file).",
              "A view marked *no UI test* is not constructed by any test; the listed tests are the closest ones.", "",
              "| Files | UI tests | Note |", "| --- | --- | --- |"]
    if styles:
        lines.append("| " + ", ".join(f"`{p}`" for p in styles["paths"]) + " | " + ", ".join(f"`{n}`" for n in styles["tests"]) + " | shared styles: a few representative suites |")
    for view in views:
        note = view.get("note", "")
        if view.get("driven") is False:
            note = ("*no UI test*" + (": " + note if note else ""))
        lines.append("| " + ", ".join(f"`{p}`" for p in view["paths"]) + " | " + ", ".join(f"`{n}`" for n in view["tests"]) + f" | {note} |")
    lines.append("")
    translations = data.get("translations", {})
    if translations:
        lines += ["## Translation files", "",
                  "`Editor/Assets/Translations/<Prefix>.<lang>.json` selects the UI tests of the feature that owns the prefix.", "",
                  "| Prefix | Feature |", "| --- | --- |"]
        lines += [f"| `{prefix}` | `{owner}` |" for prefix, owner in sorted(translations.items())]
        lines.append("")
    unassigned = data.get("unassigned", [])
    if unassigned:
        lines += ["## Not tied to a feature", "", "| Kind | Name | Why |", "| --- | --- | --- |"]
        lines += [f"| {item['kind']} | `{item['name']}` | {item.get('reason', '')} |" for item in unassigned]
        lines.append("")
    return "\n".join(lines)


def main():
    data = native_tests.with_native_tests(json.loads(DATA.read_text(encoding="utf-8")), NATIVE_TESTS)
    errors = problems(with_questions(native_tests.with_native_tests(json.loads(DATA.read_text(encoding="utf-8")), NATIVE_TESTS)))
    for error in errors:
        print("test-features.json: " + error, file=sys.stderr)
    page = render(data)
    if "--check" in sys.argv:
        current = PAGE.read_text(encoding="utf-8") if PAGE.exists() else ""
        if current.replace("\r\n", "\n") != page:
            print(f"{PAGE.relative_to(ROOT)} is out of date: run python Tools/Write-FeatureGraph.py", file=sys.stderr)
            return 1
        if errors:
            return 1
        print("Feature graph page is up to date.")
        return 0
    if errors:
        return 1
    PAGE.write_text(page, encoding="utf-8", newline="\n")
    print(f"wrote {PAGE.relative_to(ROOT)} ({len(data['features'])} features)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
