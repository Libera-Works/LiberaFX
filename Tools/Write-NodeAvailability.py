"""Write the generated "usable nodes" lists in the documentation from the node definitions' places (#121).

Every node definition (Editor/Assets/Nodes/*.json) says where it is usable in its "places" object
(docs/design/node-availability.md). This script rewrites the blocks between

    <!-- node-availability:<place>:begin -->
    <!-- node-availability:<place>:end -->

in the English and Japanese pages listed in PAGES with the display names of the nodes usable in <place>.
Run it after changing a node's places; --check fails when a page is out of date (the .NET suite
--node-availability also compares the GPU Render Graph list with the C# reading of the definitions).
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / "Editor/Assets"
PAGES = ("render-graph.md",)

PLACES = ("effect", "spawnable", "emission", "particle", "cpuSpawn", "cpuUpdate", "gpuSpawn", "gpuUpdate", "cpuRender", "gpuRender",
          "customTopology", "pointAttributes", "field", "topology", "attribute", "localField", "constraint",
          "proceduralTexture", "proceduralMaterial", "proceduralModel", "previewMotion")
DEFAULT_PLACES = ("effect", "spawnable", "emission", "cpuSpawn", "cpuUpdate", "cpuRender", "customTopology", "pointAttributes", "previewMotion")
# One name for both stages of a particle, as in NodePlaces.cs.
STAGES = {"cpuStage": ("cpuSpawn", "cpuUpdate"), "gpuStage": ("gpuSpawn", "gpuUpdate")}
USES = ("usable", "lowered", "unusable")
# Graph plumbing that is usable everywhere; the pages say so once instead of listing it.
# "Logic Runtime" (#359) and "Math Runtime" (#361) nodes are made by a compile; no menu offers them.
PLUMBING_GROUPS = {"Group boundary", "Logic Runtime", "Math Runtime"}
PLUMBING_KINDS = {"Comment", "GraphGroup", "Reroute", "NamedRerouteDeclaration", "NamedRerouteUsage"}
BLOCK = re.compile(r"(<!-- node-availability:(?P<place>\w+):begin -->\n)(?P<body>.*?)(<!-- node-availability:(?P=place):end -->)",
                   re.S)


def load(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def places(node):
    """The use of every place, read like NodePlaces.Parse: absent = default; groups first, then single places."""
    raw = node.get("places")
    if raw is None:
        defaults = ("particle",) if node.get("rendererTarget") else DEFAULT_PLACES
        return {place: ("usable" if place in defaults else "unusable") for place in PLACES}
    if not isinstance(raw, dict):
        raise ValueError(f"{node['kind']}: places must be an object")
    result = {place: "unusable" for place in PLACES}
    for group, members in (("all", PLACES), ("default", DEFAULT_PLACES), *STAGES.items()):
        if group in raw:
            for place in members:
                result[place] = raw[group]
    for key, use in raw.items():
        if use not in USES:
            raise ValueError(f"{node['kind']}: unknown use '{use}' for '{key}'")
        if key in PLACES:
            result[key] = use
        elif key not in ("all", "default", *STAGES):
            raise ValueError(f"{node['kind']}: unknown place '{key}'")
    if all(use == "unusable" for use in result.values()):
        raise ValueError(f"{node['kind']}: usable nowhere")
    return result


def usable(node, place):
    return places(node)[place] in ("usable", "lowered")


# The Enum nodes have no JSON: GraphEnumBranchSchema.cs makes them, with NodePlaces.DefaultAndGpu.
ENUM_NODES = [{"kind": name, "name": name, "displayNameKey": f"EnumBranches.{name}",
               "places": {"default": "usable", "gpuRender": "usable", "gpuStage": "usable"}}
              for name in ("Value", "SelectFloat", "SelectFloatX2", "SelectFloatX3", "SelectFloatX4", "SelectColor")]


def node_files():
    """The node definitions. One with a "sharedNode" takes from that node what it leaves out, as the editor does (#114)."""
    found = [load(path) for path in sorted((ASSETS / "Nodes").glob("*.json"))]
    kinds = {node["kind"]: node for node in found}
    names = ("name", "displayNameKey", "hint")
    for node in found:
        if not (shared := kinds.get(node.get("sharedNode"))):
            continue
        pairs = [(node, shared, names)]
        for field in ("inputPorts", "parameters"):
            others = {item["id"]: item for item in shared.get(field) or []}
            pairs += [(item, others[item["id"]], names + ("type", "defaultValue") if field == "parameters" else names)
                      for item in node.get(field) or [] if item["id"] in others]
        # One output that is not written down is called Value.
        pairs += [(item, other, names) for item, other in zip(node.get("outputPorts") or [], shared.get("outputPorts") or [{"name": "Value"}])]
        for item, other, keys in pairs:
            if "name" not in item:
                item.update({key: other[key] for key in keys if key in other and key not in item})
            elif "displayNameKey" not in item and "displayNameKey" in other:
                item["displayNameKey"] = other["displayNameKey"]
    return found


def nodes():
    return node_files() + ENUM_NODES


def translations(language):
    return {key: value for path in sorted((ASSETS / "Translations").glob(f"*.{language}.json"))
            for key, value in load(path).items()}


def listing(place, language):
    strings = translations(language)
    names = sorted({strings.get(node.get("displayNameKey"), node["name"]) for node in nodes()
                    if usable(node, place) and node["kind"] not in PLUMBING_KINDS and
                    node.get("group") not in PLUMBING_GROUPS and not node.get("hidden")},
                   key=str.casefold)
    separator = "、" if language == "ja" else ", "
    return separator.join(names) + "\n"


def render(text, language):
    return BLOCK.sub(lambda match: match.group(1) + listing(match.group("place"), language) + match.group(4), text)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="Fail when a page is out of date instead of writing it.")
    check = parser.parse_args().check
    stale = []
    for page in PAGES:
        for language, path in (("en", ROOT / "docs" / "site" / page), ("ja", ROOT / "docs" / "site" / "ja" / page)):
            text = path.read_text(encoding="utf-8")
            if not BLOCK.search(text):
                raise SystemExit(f"{path}: no node-availability block")
            updated = render(text, language)
            if updated != text:
                stale.append(path)
                if not check:
                    path.write_text(updated, encoding="utf-8", newline="\n")
    if check and stale:
        print("Out of date (run python Tools/Write-NodeAvailability.py): " + ", ".join(map(str, stale)), file=sys.stderr)
        return 1
    print(("Checked" if check else "Wrote") + f" the node-availability blocks of {len(PAGES)} page(s) in English and Japanese.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
