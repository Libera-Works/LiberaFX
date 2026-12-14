#!/usr/bin/env python3
"""Write the third-party notices of the LIBERA FX releases (#222).

Outputs (checked in, shipped by the release packaging):
  THIRD-PARTY-NOTICES.txt                               editor + converter (every shipped NuGet package of the
                                                         release projects, the Inter font, the .NET runtimes)
  Runtime/Integrations/Godot/THIRD-PARTY-NOTICES.txt    the Godot copy-ready folder (godot-cpp)

The NuGet packages come from the restored release projects (obj/project.assets.json of each project in
Tools/ThirdParty/manifest.json), so transitive packages are included. License texts come from the package
itself when it ships one (LICENSE*, plus its own THIRD-PARTY-NOTICES), otherwise from Tools/ThirdParty/licenses
with the nuspec copyright. A package whose license is unknown or not in the manifest's allowed list (GPL,
LGPL, AGPL, ...) stops the script.

Usage:
  python Tools/Write-ThirdPartyNotices.py           restore first (dotnet restore / build), then write
  python Tools/Write-ThirdPartyNotices.py --check   exit 1 when a written file is stale or a license is refused
"""
from __future__ import annotations

import html
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
THIRD_PARTY = ROOT / "Tools" / "ThirdParty"
TOOL_OUTPUT = ROOT / "THIRD-PARTY-NOTICES.txt"
GODOT_OUTPUT = ROOT / "Runtime" / "Integrations" / "Godot" / "THIRD-PARTY-NOTICES.txt"
RULE = "=" * 79
LICENSE_FILE = re.compile(r"(?i)^licen[cs]e(\.(txt|md))?$")
NOTICE_FILE = re.compile(r"(?i)^(third-?party-?notices|thirdpartynotices)(\.(txt|md))?$")


class NoticeError(Exception):
    pass


def read_text(path: Path) -> str:
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    return text.replace("\r\n", "\n").replace("\r", "\n").rstrip() + "\n"


def license_template(spdx: str) -> str | None:
    path = THIRD_PARTY / "licenses" / f"{spdx}.txt"
    return read_text(path) if path.is_file() else None


def nuspec_fields(package_dir: Path) -> dict:
    specs = sorted(package_dir.glob("*.nuspec"))
    if not specs:
        raise NoticeError(f"no .nuspec in {package_dir} (restore the release projects first)")
    text = specs[0].read_text(encoding="utf-8-sig", errors="replace")

    def field(pattern: str) -> str:
        match = re.search(pattern, text, re.S)
        return html.unescape(match.group(1).strip()) if match else ""

    return {
        "licenseType": field(r'<license\s+type="(\w+)"'),
        "license": field(r"<license[^>]*>([^<]*)</license>"),
        "licenseUrl": field(r"<licenseUrl>([^<]*)</licenseUrl>"),
        "copyright": field(r"<copyright>([^<]*)</copyright>"),
        "projectUrl": field(r"<projectUrl>([^<]*)</projectUrl>"),
    }


def restored_packages(manifest: dict) -> list[dict]:
    packages: dict[str, dict] = {}
    for project in manifest["projects"]:
        assets_path = (ROOT / project).parent / "obj" / "project.assets.json"
        if not assets_path.is_file():
            raise NoticeError(f"{assets_path.relative_to(ROOT)} is missing: run `dotnet restore {project}` first")
        assets = json.loads(assets_path.read_text(encoding="utf-8-sig"))
        folders = [Path(folder) for folder in assets.get("packageFolders", {})]
        names: set[str] = set()
        for target in assets.get("targets", {}).values():
            for key, entry in target.items():
                if entry.get("type") == "package":
                    names.add(key)
        for key in names:
            name, version = key.split("/", 1)
            library = assets["libraries"].get(key, {})
            relative = library.get("path", f"{name.lower()}/{version.lower()}")
            directory = next((folder / relative for folder in folders if (folder / relative).is_dir()), None)
            if directory is None:
                raise NoticeError(f"package folder of {name} {version} not found (restore first)")
            packages[name.lower()] = {"id": name, "version": version, "dir": directory}
    return sorted(packages.values(), key=lambda package: package["id"].lower())


def package_entry(package: dict, manifest: dict) -> dict:
    fields = nuspec_fields(package["dir"])
    name = package["id"]
    if fields["licenseType"] == "expression":
        spdx = fields["license"]
    elif name in manifest["fileLicenses"]:
        spdx = manifest["fileLicenses"][name]
    else:
        raise NoticeError(f"{name} {package['version']}: license is not an SPDX expression "
                          f"(type '{fields['licenseType'] or 'none'}', url '{fields['licenseUrl']}'); "
                          "add it to fileLicenses in Tools/ThirdParty/manifest.json after reading the license")
    if spdx not in manifest["allowed"]:
        raise NoticeError(f"{name} {package['version']}: license '{spdx}' is not allowed "
                          f"({', '.join(manifest['allowed'])})")
    files = sorted(path for path in package["dir"].iterdir() if path.is_file())
    own = next((path for path in files if LICENSE_FILE.match(path.name)), None)
    if fields["licenseType"] == "file":
        own = package["dir"] / fields["license"]
        if not own.is_file():
            raise NoticeError(f"{name}: license file {fields['license']} is missing")
    copyright_line = fields["copyright"] or f"Copyright (c) the {name} authors"
    if own is not None:
        text = read_text(own)
    else:
        template = license_template(spdx)
        if template is None:
            raise NoticeError(f"{name}: no license text in the package and no Tools/ThirdParty/licenses/{spdx}.txt")
        text = template.replace("{copyright}", copyright_line) if "{copyright}" in template \
            else f"{copyright_line}\n\n{template}"
    notices = [read_text(path) for path in files if NOTICE_FILE.match(path.name)]
    return {"name": name, "version": package["version"], "license": spdx, "copyright": copyright_line,
            "url": fields["projectUrl"], "text": text, "notices": notices}


def component_entry(component: dict, manifest: dict) -> dict:
    spdx = component["license"]
    if spdx not in manifest["allowed"]:
        raise NoticeError(f"{component['name']}: license '{spdx}' is not allowed")
    if component.get("licenseFile"):
        text = read_text(THIRD_PARTY / component["licenseFile"])
    else:
        template = license_template(spdx)
        if template is None:
            raise NoticeError(f"{component['name']}: no Tools/ThirdParty/licenses/{spdx}.txt")
        text = template.replace("{copyright}", component["copyright"])
    return {"name": component["name"], "version": "", "license": spdx, "copyright": component.get("copyright", ""),
            "url": component.get("url", ""), "note": component.get("note", ""), "text": text, "notices": []}


def render(title: str, intro: str, entries: list[dict]) -> str:
    lines = [f"LIBERA FX - third-party notices ({title})", "",
             "Generated by Tools/Write-ThirdPartyNotices.py from the release projects and",
             "Tools/ThirdParty/manifest.json. Do not edit by hand.", "", intro, "", "Summary", ""]
    width = max((len(f"{entry['name']} {entry['version']}".strip()) for entry in entries), default=0)
    for entry in entries:
        label = f"{entry['name']} {entry['version']}".strip()
        lines.append(f"  {label.ljust(width)}  {entry['license']}")
    # Packages with the same license text share one block (most Avalonia / Dock packages).
    groups: list[tuple[str, list[dict]]] = []
    for entry in entries:
        for text, members in groups:
            if text == entry["text"]:
                members.append(entry)
                break
        else:
            groups.append((entry["text"], [entry]))
    for text, members in groups:
        lines += ["", RULE]
        for entry in members:
            label = f"{entry['name']} {entry['version']}".strip()
            lines.append(f"{label} ({entry['license']})" + (f" - {entry['url']}" if entry["url"] else ""))
            if entry.get("note"):
                lines.append(f"  {entry['note']}")
        lines += [RULE, "", text.rstrip()]
    seen: set[str] = set()
    for entry in entries:
        for notice in entry["notices"]:
            if notice in seen:
                continue
            seen.add(notice)
            shipped = [other["name"] for other in entries if notice in other["notices"]]
            lines += ["", RULE, "Third-party notices shipped with " + ", ".join(shipped), RULE, "", notice.rstrip()]
    return "\n".join(lines).rstrip() + "\n"


def build() -> dict[Path, str]:
    manifest = json.loads((THIRD_PARTY / "manifest.json").read_text(encoding="utf-8"))
    excluded = {name.lower() for name in manifest["excluded"]}
    packages = [package_entry(package, manifest) for package in restored_packages(manifest)
                if package["id"].lower() not in excluded]
    components = {product: [component_entry(component, manifest) for component in manifest["components"]
                            if product in component["products"]] for product in ("tool", "godot")}
    tool = render("editor and converter",
                  "The LIBERA FX editor and converter (MIT, see LICENSE) include the following third-party\n"
                  "software. Each entry names its license; the full texts follow the summary.",
                  packages + components["tool"])
    godot = render("Godot runtime",
                   "The LIBERA FX Godot runtime (MIT, see LICENSE) includes the following third-party\n"
                   "software. The Unreal and Unity runtimes and the Core SDK contain no third-party code.",
                   components["godot"])
    return {TOOL_OUTPUT: tool, GODOT_OUTPUT: godot}


def main(argv: list[str]) -> int:
    check = "--check" in argv
    try:
        outputs = build()
    except NoticeError as error:
        print(f"third-party notices: {error}", file=sys.stderr)
        return 1
    stale = []
    for path, text in outputs.items():
        current = path.read_text(encoding="utf-8").replace("\r\n", "\n") if path.is_file() else None
        if current == text:
            continue
        if check:
            stale.append(path.relative_to(ROOT).as_posix())
        else:
            path.write_bytes(text.encode("utf-8"))
            print(f"wrote {path.relative_to(ROOT).as_posix()}")
    if stale:
        print("third-party notices are stale (python Tools/Write-ThirdPartyNotices.py): " + ", ".join(stale),
              file=sys.stderr)
        return 1
    if check:
        print("third-party notices: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
