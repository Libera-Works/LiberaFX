"""Generate the public, bilingual reference for built-in authoring nodes.

  python Tools/Generate-NodeReference.py docs/site
  python Tools/Generate-NodeReference.py --check      fails when the committed pages in docs/site are out of date, writes nothing"""

import argparse
import importlib.util
import sys
import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Editor/Assets"
sys.dont_write_bytecode = True
_SPEC = importlib.util.spec_from_file_location("node_availability", Path(__file__).with_name("Write-NodeAvailability.py"))
AVAILABILITY = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(AVAILABILITY)
STAGE_NAMES = {"cpuStage": ("CPU stage", "CPU ステージ"), "gpuStage": ("GPU stage", "GPU ステージ")}
PLACE_NAMES = {
    "effect": ("Effect Graph", "Effect Graph"), "spawnable": ("Spawnable Group", "Spawnable Group"),
    "emission": ("Emission", "Emission"), "particle": ("particle level", "パーティクル直下"),
    "cpuSpawn": ("CPU Spawn stage", "CPU の Spawn ステージ"), "cpuUpdate": ("CPU Update stage", "CPU の Update ステージ"),
    "gpuSpawn": ("GPU Spawn stage", "GPU の Spawn ステージ"), "gpuUpdate": ("GPU Update stage", "GPU の Update ステージ"),
    "cpuRender": ("CPU Render Graph", "CPU Render Graph"), "gpuRender": ("GPU Render Graph", "GPU Render Graph"),
    "customTopology": ("Custom Topology", "Custom Topology"), "pointAttributes": ("Point Attributes", "Point Attributes"),
    "previewMotion": ("Motion graph of the preview", "プレビューの動きのグラフ"),
    "field": ("World Field", "World Field"), "topology": ("Topology", "Topology"), "attribute": ("Attribute", "Attribute"),
    "localField": ("Local Field", "Local Field"), "constraint": ("particle's Constraint", "パーティクルの Constraint"),
    "proceduralTexture": ("Procedural Texture", "Procedural Texture"),
    "proceduralMaterial": ("Procedural Material", "Procedural Material"),
    "proceduralModel": ("Procedural Model", "Procedural Model"),
}
INTERNAL_PREFIXES = ("MatrixRuntime", "LifecycleRuntime", "LogicRuntime", "MathRuntime", "VariableRuntime", "GameIoRuntime", "TemporalPrevious",
                     # What Point Set nodes lower to.
                     "CpuParticlePointSetRuntime", "CpuParticleLocationRuntime", "CpuParticleEmitterRuntime")
INTERNAL_KINDS = {"String", "InterpolationMode", "FinishStateActive", "FinishStateTime", "FinishStateProgress", "RuntimeEffectAge", "RealEffectAge", "RealInstanceAge", "RealDeltaTime",
                  "CpuParticleNeighborScalar", "CpuParticleNeighborVec3", "CpuParticleNeighborBool",
                  "CpuParticleReadByIdScalar", "CpuParticleReadByIdVec2", "CpuParticleReadByIdVec3", "CpuParticleReadByIdColor",
                  "CpuParticleWorldFieldScalarAt", "CpuParticleWorldFieldVec3At", "CpuParticleWorldFieldColorAt",
                  # What a Particle card with Runs on = GPU becomes when it is compiled.
                  "GpuParticle", "GpuParticleSpriteRenderer", "GpuParticleModelRenderer", "GpuParticleMetaballRenderer", "GpuParticleRibbonRenderer",
                  "GpuParticleDecalRenderer", "GpuParticleLightRenderer",
                  "CpuParticleReadByIdBool", "CpuParticlePathScalar", "CpuParticlePathBool",
                  # Unreleased until its Break-segment semantics pass review.
                  "CpuParticlePathPosition",
                  # Graph containers of the file's cards and a particle's Topology and Constraint graphs, not placeable nodes.
                  "FieldLayer", "TopologyLayer", "AttributeLayer", "ParticleConnectLayer", "ParticleTopologyLayer", "ParticleConstraintLayer", "LocalFieldLayer",
                  "LocalTopologyLayer", "PreviewMotionLayer"}


def load(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def translations(language):
    return AVAILABILITY.translations(language)


def label(definition, strings):
    return strings.get(definition.get("displayNameKey"), definition["name"])


def value_label(definition, strings):
    """The name of a pin or a value, with the type or the range that the editor shows in the tooltip."""
    name = label(definition, strings)
    hint = strings.get(f"{definition.get('displayNameKey')}.Hint", definition.get("hint"))
    if not hint:
        return name
    return f"{name}（{hint}）" if re.search("[\u3000-\u9fff]", name + hint) else f"{name} ({hint})"


def note(node, strings, language):
    if node.get("descriptionKey") in strings:
        return strings[node["descriptionKey"]]
    kind, group = node["kind"], node["group"]
    if group == "Parameter nodes":
        return ("設定した値をグラフで使います。" if language == "ja" else "Supply a value configured in the inspector.")
    if group in {"Group boundary", "Spawnable Group", "Game I/O", "Instance Game I/O"}:
        scope = {
            "Group boundary": ("the containing Group", "所属する Group"),
            "Spawnable Group": ("the Spawnable template", "Spawnable テンプレート"),
            "Game I/O": ("the effect root and host", "エフェクトのルートとホスト"),
            "Instance Game I/O": ("a spawned instance and host", "生成済みインスタンスとホスト"),
        }[group]
        direction = "input" if "Input" in kind else "output"
        channel = "signal" if kind.endswith("Signal") else "value"
        if language == "ja":
            caption = {"input": "入力", "output": "出力"}[direction]
            return f"{scope[1]}の境界に{'Signal' if channel == 'signal' else '値'}の{caption}を作ります。"
        return f"Define a {channel} {direction} at the boundary of {scope[0]}."
    raise ValueError(f"No {language} explanation for {kind}")


def code(value):
    return f"`{str(value).replace('`', '’')}`"


def ports(node, field, strings, japanese):
    declared = node.get(field)
    direction = "input" if field == "inputPorts" else "output"
    dynamic = [group for group in node.get("dynamicPins", []) if group.get("direction", "input") == direction]
    if node["kind"] == "Comment" or (declared == [] and not dynamic):
        return "なし" if japanese else "None"
    entries = []
    if declared is None:
        if not dynamic:
            return ("定義上の既定ピン" if japanese else "Implicit definition port") + f": {code(node['portType'])}"
    else:
        entries.extend(
            f"{value_label(port, strings)} {code(port['id'])}: {code(port.get('portType', node['portType']))}"
            for port in declared
        )
    for group in dynamic:
        min_count = group.get("minCount", 0)
        max_count = group.get("maxCount", 64)
        default_count = group.get("defaultCount", min_count)
        prefix = group["idPrefix"]
        template = group["nameTemplate"]
        end_label = "∞" if max_count is None else str(max_count - 1)
        count_limit = "∞" if max_count is None else str(max_count)
        name_range = template.replace("{0}", f"0–{end_label}").replace("{A}", "A, B, …")
        id_range = f"{prefix}0..{end_label}"
        port_type = group.get("portType", node["portType"])
        if japanese:
            entries.append(f"{name_range} {code(id_range)}: {code(port_type)}（動的 {min_count}〜{count_limit}、既定 {default_count}）")
        else:
            entries.append(f"{name_range} {code(id_range)}: {code(port_type)} (dynamic {min_count}–{count_limit}, default {default_count})")
    return ", ".join(entries)


def parameters(node, strings, enums, japanese):
    items = []
    # The number of a pin that "+" adds (#359) stands with the pin.
    pins = {f"{group['idPrefix']}{index}" for group in node.get("dynamicPins", []) for index in range(group.get("maxCount") or 0)}
    for parameter in node.get("parameters", []):
        if parameter.get("hidden", False) or parameter["id"] in pins:
            continue
        kind = parameter["type"]
        default = parameter["defaultValue"]
        enum = enums.get(kind[5:]) if kind.startswith("enum:") else None
        if enum:
            kind = enum["name"]
            options = {value["value"]: label(value, strings) for value in enum["values"]}
            default_text = f"{options[default]} ({default})" if default in options else code(default)
            choices = " / ".join(options.values())
        else:
            default_text = code(json.dumps(default, ensure_ascii=False))
            # The stored names stand beside the shown ones: automation writes them.
            editor = parameter.get("editor") or {}
            choices = " / ".join(f"{label(value, strings)} {code(value['value'])}" for value in editor["choices"]) if editor.get("kind") == "pictures" else None
        line = f"- {value_label(parameter, strings)} {code(parameter['id'])} ({code(kind)}): {default_text}"
        if choices:
            line += f" — {'選択肢' if japanese else 'Options'}: {choices}"
        items.append(line)
    return items


# Numeric family anchors are already public; new families use stable textual IDs.
LEGACY_FAMILIES = (
    "Curve nodes", "Debug (Preview Only)", "GPU", "Game I/O", "Graph nodes",
    "Group boundary", "Instance Game I/O", "Lifecycle", "Logic", "Math", "Matrices",
    "Matrices / Transforms", "Orientation", "Parameter nodes", "Rendering",
    "Signal nodes", "Spawnable Group", "Utilities", "Vectors",
)

CATEGORIES = [
    ("control", "Flow and lifecycle", "実行フローと寿命",
     ("Signal nodes", "Lifecycle", "Spawnable Group", "Logic", "Emission")),
    ("values", "Values and math", "値と演算",
     ("Parameter nodes", "Math", "Vectors", "Matrices", "Orientation", "Quaternion", "Random", "Curve nodes")),
    ("composition", "Groups and host I/O", "Group とホスト入出力",
     ("Graph nodes", "Group boundary", "Game I/O", "Instance Game I/O", "Matrices / Transforms")),
    ("visuals", "Rendering and particles", "描画とパーティクル",
     ("Rendering", "Ribbon", "Emitters", "CPU Particles", "GPU")),
    ("tools", "Authoring and preview", "オーサリングとプレビュー", ("Utilities", "Debug (Preview Only)")),
]


def usable_in(node, japanese):
    """Where the node is usable, from its definition's places (#121, docs/design/node-availability.md)."""
    uses = AVAILABILITY.places(node)
    if all(use != "unusable" for use in uses.values()):
        return "すべてのグラフ" if japanese else "every graph"
    names = []
    for place in AVAILABILITY.PLACES:
        if uses[place] == "unusable":
            continue
        both = next((stage for stage, parts in AVAILABILITY.STAGES.items() if place in parts and len({uses[part] for part in parts}) == 1), None)
        if both and place == AVAILABILITY.STAGES[both][1]:
            continue
        name = (STAGE_NAMES[both] if both else PLACE_NAMES[place])[1 if japanese else 0]
        names.append(name + ("（置き換え）" if japanese else " (lowered)") if uses[place] == "lowered" else name)
    return ("、" if japanese else ", ").join(names)


def subfamily(group, kind):
    if group == "Math":
        if kind.startswith("Int32") or kind == "FloatToInt32":
            return "integers", "Integers and conversions", "整数と型変換"
        if kind in {"ATan", "ATan2", "Cos", "DegToRad", "NormalizeDeg", "NormalizeRad",
                    "PI", "RadToDeg", "Sin", "Tan", "TwoPI"}:
            return "angles", "Angles and trigonometry", "角度と三角関数"
        if kind == "Time":
            return "time", "Time", "時間"
        return "scalars", "Scalar operations", "スカラー演算"
    if group == "Vectors":
        if kind.startswith(("Break", "Compose", "Mask")) or "To" in kind:
            return "components", "Components and conversions", "成分と型変換"
        if kind.startswith(("Cross", "Dot", "Length", "Normalize")):
            return "geometry", "Geometry", "幾何演算"
        return "arithmetic", "Vector arithmetic", "ベクトル演算"
    if group == "Spawnable Group":
        if kind.startswith("SpawnInput"):
            return "inputs", "Spawnable inputs", "Spawnable の入力"
        if kind.startswith("SpawnOutput"):
            return "outputs", "Spawnable outputs", "Spawnable の出力"
        return "scope", "Instance events and age", "インスタンスのイベントと経過時間"
    return None


def render(nodes, enums, modules, language):
    japanese = language == "ja"
    strings = translations(language)
    groups = {}
    for node in nodes:
        groups.setdefault(node["group"], []).append(node)
    text = [
        "---", f"title: {'標準ノード図鑑' if japanese else 'Built-in Node Reference'}", "---", "",
        "[トップ](index.md) · [画面リファレンス](editor-reference.md) · [グラフ制作ガイド](authoring.md)"
        if japanese else
        "[Home](index.md) · [Editor reference](editor-reference.md) · [Graph authoring](authoring.md)",
        "", "# 標準ノード図鑑" if japanese else "# Built-in Node Reference", "",
        "ピン・型・既定値の意味は[グラフの用語](glossary.md#graphs)を参照してください。"
        if japanese else
        "See the [graph glossary](glossary.md#graphs) for pins, types, and defaults.", "",
        "**新規作成時に置かれる Signal は [開始時（On Start）](#node-onstart) です。** 削除してもノード一覧から再作成できます。Spawnable Group の分類にありますが、エフェクトのルートでも使います。通常の [Signal（Signal）](#node-signal) とは別のノードです。"
        if japanese else
        "**The signal node in a new project is [On Start](#node-onstart).** If deleted, add it again from the node list. It is listed under Spawnable Group but also works in the effect root. It is separate from the ordinary [Signal](#node-signal) node.", "",
        "追加された10種類の演算と使用例は[スカラー演算の使い方](scalar-math-nodes.md)を参照してください。更新後のランタイム・SDK が必要です。"
        if japanese else
        "See [scalar math recipes](scalar-math-nodes.md) for the ten new operations and examples. These require the updated runtime/SDK.", "",
        "[CPU Particle](cpu-particles.md) と[リボンレンダラー](ribbon-renderer.md)には、専用の制作手順と対応範囲の説明があります。"
        if japanese else
        "See [CPU particles](cpu-particles.md) and [Ribbon renderers](ribbon-renderer.md) for their dedicated workflows and support boundaries.", "",
        "[クォータニオンと乱数](quaternion-random.md)では、回転の表現と再現可能な乱数の使い方を説明します。"
        if japanese else
        "See [quaternions and random values](quaternion-random.md) for rotation conventions and reproducible sampling.", "",
        f"標準ノードの {len(nodes)} 定義を掲載しています。一部の型別定義は、独立した検索項目ではなく、接続に応じて切り替わります。ピンと既定値は基本定義のものです。掲載は全エンジンでの再生を保証するものではありません。"
        if japanese else
        f"This reference covers {len(nodes)} built-in authoring definitions. Some typed variants are selected by connections rather than listed separately in search. Pins and defaults come from the base definitions. Inclusion does not guarantee playback on every engine.",
        "",
    ]
    families = {}
    for group, entries in sorted(groups.items()):
        title = next((strings[n["groupNameKey"]] for n in entries if n.get("groupNameKey") in strings), group)
        if japanese:
            title = {"Graph nodes": "グラフ", "Utilities": "ユーティリティ", "Curve nodes": "カーブ",
                     "Parameter nodes": "パラメーター", "Signal nodes": "Signal",
                     "Debug (Preview Only)": "デバッグ（プレビュー専用）",
                     "Group boundary": "Group の入出力"}.get(title, title)
        if group == "Matrices / Transforms":
            title = "ホストから受け取る変換" if japanese else "Host transforms"
        buckets = {}
        for node in sorted(entries, key=lambda n: n["kind"].casefold()):
            buckets.setdefault(subfamily(group, node["kind"]), []).append(node)
        family_id = (LEGACY_FAMILIES.index(group) if group in LEGACY_FAMILIES else
                     "group-" + re.sub(r"[^a-z0-9]+", "-", group.casefold()).strip("-"))
        families[group] = (family_id, title, buckets)
    categories = list(CATEGORIES)
    categorized = {group for _, _, _, group_names in categories for group in group_names}
    uncategorized = tuple(group for group in families if group not in categorized)
    if uncategorized:
        categories.append(("other", "Other definitions", "その他の定義", uncategorized))
    for category, en, ja, group_names in categories:
        text.append(f"- [{ja if japanese else en}](#category-{category})")
        for group in group_names:
            if group not in families:
                continue
            index, title, buckets = families[group]
            text.append(f"  - [{title} ({sum(map(len, buckets.values()))})](#family-{index})")
            for bucket, entries in buckets.items():
                if bucket:
                    slug, bucket_en, bucket_ja = bucket
                    text.append(f"    - [{bucket_ja if japanese else bucket_en} ({len(entries)})](#family-{index}-{slug})")
    module_title = "標準 Group モジュール" if japanese else "Standard Group Modules"
    text.append(f"- [{module_title} ({len(modules)})](#standard-modules)")
    for category, en, ja, group_names in categories:
        text += ["", f'<span id="category-{category}"></span>', f"## {ja if japanese else en}", ""]
        for group in group_names:
            if group not in families:
                continue
            index, title, buckets = families[group]
            # Its own name for the link: a group may have the title of one of its nodes (CPU Particle).
            text += [f"### {title} {{#family-{index}}}", ""]
            for bucket, entries in buckets.items():
                if bucket:
                    slug, bucket_en, bucket_ja = bucket
                    text += [f'<span id="family-{index}-{slug}"></span>', f"#### {bucket_ja if japanese else bucket_en}", ""]
                heading = "#####" if bucket else "####"
                for node in entries:
                    identifier = node["kind"]
                    text += [
                        f'<span id="node-{identifier.lower()}"></span>', f"{heading} {label(node, strings)}", "",
                        f"`{identifier}` — {note(node, strings, language)}", "",
                        f"- **{'入力' if japanese else 'Inputs'}:** {ports(node, 'inputPorts', strings, japanese)}",
                        f"- **{'出力' if japanese else 'Outputs'}:** {ports(node, 'outputPorts', strings, japanese)}",
                        f"- **{'使える場所' if japanese else 'Usable in'}:** {usable_in(node, japanese)}",
                    ]
                    if node.get("needs"):
                        text.append(f"- **{'エンジンに必要な機能' if japanese else 'Needs from the engine'}:** " + ("、" if japanese else ", ").join(
                            strings[f"EngineFeature.{need}"] for need in node["needs"]) +
                            ("（[レンダラーごとの表](engine-differences.md#renderers)）" if japanese else " ([what each renderer can draw](engine-differences.md#renderers))"))
                    if node.get("keywords"):
                        text.append(f"- **{'検索でも見つかる語' if japanese else 'Also found by'}:** " +
                                    ", ".join(code(keyword) for keyword in node["keywords"]))
                    if items := parameters(node, strings, enums, japanese):
                        text += [f"- **{'設定と既定値' if japanese else 'Settings and defaults'}:**"] + [
                            f"  {item}" for item in items]
                    text.append("")
    text += ["", '<span id="standard-modules"></span>', f"## {module_title}", "",
             "同梱モジュールはロック済みの再利用 Group です。中のグラフを変更する場合は、プロジェクトライブラリへ複製してください。"
             if japanese else
             "These bundled modules are locked reusable groups. Clone one to your project library to edit its internal graph.", ""]
    fields = [
        ("inputsKey", "Inputs", "入力"), ("outputsKey", "Outputs", "出力"),
        ("phaseKey", "Phase", "フェーズ"), ("unitsKey", "Units", "単位"),
        ("stateKey", "State", "状態"), ("backendKey", "Backend", "バックエンド"),
    ]
    for module in modules:
        text += [f"### {strings[module['nameKey']]}", "", strings[module["descriptionKey"]], ""]
        for key, english, ja in fields:
            text.append(f"- **{ja if japanese else english}:** {strings[module[key]]}")
        for parameter in module["parameters"]:
            text.append(f"- **{strings[parameter['nameKey']]}:** {strings[parameter['descriptionKey']]}")
        text.append("")
    return "\n".join(text)


def use_assets(path):
    global ASSETS
    ASSETS = path
    AVAILABILITY.ASSETS = path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("site", type=Path, nargs="?", help="Staged Jekyll site directory")
    parser.add_argument("--check", action="store_true", help="Compare the pages in docs/site instead of writing them")
    parser.add_argument("--assets", type=Path, default=ASSETS,
                        help="Assets folder of the documented checkout (a release tag's for the Pages root, #288)")
    args = parser.parse_args()
    if args.check == (args.site is not None):
        parser.error("name a site directory, or --check")
    target = args.site or ROOT / "docs/site"
    use_assets(args.assets.resolve())
    nodes = AVAILABILITY.node_files()
    nodes = [node for node in nodes if not (node["namespace"] == "LiberaFx" and
                                           (node["kind"].startswith(INTERNAL_PREFIXES) or node["kind"] in INTERNAL_KINDS))]
    assert nodes and len(nodes) == len({node["kind"] for node in nodes})
    enums = {enum["typeId"]: enum for path in sorted((ASSETS / "Enums").glob("*.json")) if (enum := load(path))}
    modules = [module for module in load(ASSETS / "Modules" / "manifest.json") if not module.get("legacy")]
    stale = []
    for language, directory in (("en", target), ("ja", target / "ja")):
        page, text = directory / "node-reference.md", render(nodes, enums, modules, language)
        if not args.check:
            directory.mkdir(parents=True, exist_ok=True)
            page.write_text(text, encoding="utf-8")
        elif not page.is_file() or page.read_text(encoding="utf-8") != text:
            stale.append(page.relative_to(ROOT).as_posix())
    if stale:
        sys.exit(f"Out of date (run python Tools/Generate-NodeReference.py docs/site): {', '.join(stale)}")
    print(f"{'Checked' if args.check else 'Generated'} {len(nodes)} built-in node entries and {len(modules)} standard modules in English and Japanese.")


if __name__ == "__main__":
    main()
