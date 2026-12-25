#!/usr/bin/env python3
"""What a Unity project can refer to has a fixed GUID (#290).

Scenes, prefabs, assets and assembly definitions name a file of the package by the GUID in its .meta file. Without a
tracked .meta every project makes a GUID of its own, and renaming the file breaks its scenes. So these files of the
shipped package have a tracked .meta: scripts with a component, ScriptableObject, importer, renderer feature or window,
assembly definitions, subgraphs, and the shaders a user can pick (not Hidden/). A component or ScriptableObject is also
alone in a file of its name, because splitting the file later would change its GUID.

Move a .meta with its file (git mv) and never change its GUID. The other .meta files stay out of the repository.

Usage: python Tools/Test-UnityGuids.py [--write] [repository root]
  --write  creates the missing .meta files; add them with git add -f, as .gitignore hides them"""
import re
import subprocess
import sys
import uuid
from pathlib import Path

PACKAGE = "Plugins/Unity/"
NOT_SHIPPED = (PACKAGE + "Editor/Tests/", PACKAGE + "Tests/")
SCRIPT = re.compile(r"^(?P<indent>[ \t]*)(?:\[[^\]\n]*\][ \t]*)*(?:(?:public|internal|sealed|abstract|unsafe|partial)[ \t]+)*class[ \t]+(?P<name>\w+)[ \t]*:"
                    r"[ \t]*(?:\w+\.)*(?P<base>MonoBehaviour|ScriptableObject|PlayableAsset|TrackAsset|ScriptedImporter|ScriptableRendererFeature|EditorWindow|ScriptableSingleton)\b", re.M)
GUID = re.compile(r"^guid: ([0-9a-f]{32})\s*$", re.M)
NO_BUNDLE = "  userData: \n  assetBundleName: \n  assetBundleVariant: \n"
IMPORTER = {
    ".cs": "",
    ".asmdef": "AssemblyDefinitionImporter:\n  externalObjects: {}\n" + NO_BUNDLE,
    ".shader": "ShaderImporter:\n  externalObjects: {}\n  defaultTextures: []\n  nonModifiableTextures: []\n" + NO_BUNDLE,
    ".mat": "NativeFormatImporter:\n  externalObjects: {}\n  mainObjectFileID: 2100000\n" + NO_BUNDLE,
    # The script is Shader Graph's own importer of subgraphs.
    ".shadersubgraph": "ScriptedImporter:\n  internalIDToNameTable: []\n  externalObjects: {}\n  serializedVersion: 2\n" + NO_BUNDLE
                       + "  script: {fileID: 11500000, guid: 60072b568d64c40a485e0fc55012dc9f, type: 3}\n",
}


def scripts(text):
    """(class, base) of each class Unity can save a reference to; a class inside another class is none (deeper indent)."""
    return [(match["name"], match["base"]) for match in SCRIPT.finditer(text) if len(match["indent"].expandtabs(4)) <= 4]


def needs_guid(path, text):
    suffix = Path(path).suffix
    if suffix == ".cs":
        return bool(scripts(text))
    return suffix in (".asmdef", ".shadersubgraph", ".mat") or suffix == ".shader" and not re.search(r'^\s*Shader\s+"Hidden/', text, re.M)


def self_test():
    source = "namespace A\n{\n    [X]\n    public sealed partial class B : MonoBehaviour, IDisposable\n    {\n        sealed class C : MonoBehaviour { }\n    }\n    class D : Other { }\n}\n"
    assert scripts(source) == [("B", "MonoBehaviour")], scripts(source)
    assert needs_guid("a.shader", 'Shader "Libera/A"') and not needs_guid("a.shader", '// x\nShader "Hidden/A"')
    assert needs_guid("a.asmdef", "{}") and not needs_guid("a.hlsl", "")


def main():
    self_test()
    arguments = sys.argv[1:]
    write = "--write" in arguments
    roots = [argument for argument in arguments if argument != "--write"]
    root = Path(roots[0] if roots else Path(__file__).resolve().parent.parent)
    tracked = set(subprocess.run(["git", "-C", str(root), "-c", "core.quotepath=off", "ls-files", PACKAGE],
                                 check=True, capture_output=True, text=True, encoding="utf-8").stdout.splitlines())
    problems, owners, needed = [], {}, 0
    for path in sorted(tracked):
        if path.endswith(".meta"):
            found = GUID.search((root / path).read_text(encoding="utf-8"))
            if not found:
                problems.append(f"{path}: has no GUID")
            elif found[1] in owners:
                problems.append(f"{path}: has the GUID of {owners[found[1]]}")
            else:
                owners[found[1]] = path
            if path.removesuffix(".meta") not in tracked:
                problems.append(f"{path}: its file is gone (move the .meta with the file)")
            continue
        if "/Samples~/" in path:
            # A scene of a sample names its files by GUID, and the .meta of a model holds its import settings. Unity writes it.
            needed += 1
            if path + ".meta" not in tracked:
                problems.append(f"{path}: no tracked .meta (the one that Unity wrote, with git add -f)")
            continue
        if Path(path).suffix not in IMPORTER or path.startswith(NOT_SHIPPED):
            continue
        text = (root / path).read_text(encoding="utf-8-sig")
        if not needs_guid(path, text):
            continue
        needed += 1
        if path.endswith(".cs"):
            saved = [name for name, base in scripts(text) if base in ("MonoBehaviour", "ScriptableObject")]
            if saved and saved != [Path(path).stem]:
                problems.append(f"{path}: holds {', '.join(saved)}; each needs a file of its own name")
        if path + ".meta" in tracked:
            continue
        meta = root / (path + ".meta")
        if write and not meta.exists():
            meta.write_text(f"fileFormatVersion: 2\nguid: {uuid.uuid4().hex}\n{IMPORTER[Path(path).suffix]}", encoding="utf-8", newline="\n")
            print(f"  written: {path}.meta")
        problems.append(f"{path}: no tracked .meta (run with --write, then git add -f)")
    if problems:
        print("Unity projects refer to these files by GUID:")
        for problem in problems:
            print("  " + problem)
        return 1
    print(f"OK: {needed} files a Unity project can refer to, each with a fixed GUID.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
