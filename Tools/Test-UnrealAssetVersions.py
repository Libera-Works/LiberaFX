#!/usr/bin/env python3
"""Committed Unreal assets must be saved by the oldest supported Unreal (#248).

A newer Unreal reads packages saved by an older one, not the reverse: a plugin material saved by UE 5.9 fails to
load in UE 5.8 ("Custom version is too new"), and the UE 5.8 release package would ship it. The oldest supported
version is the lowest entry of SDK/compatibility.json unreal.supportedVersions.

Every tracked .uasset/.umap is read without launching an engine: the package file summary starts with the package
tag and holds the saving engine's version (FEngineVersion), whose branch string reads "++UE5+Release-5.8". A file
whose newest branch is newer than the oldest supported version, or that names none, fails the check.

No asset may tell on which machine it was made either: no full path of an imported file and no name of a user. Unreal saves both, and the
packages of a release ship them. Tools/liberatools/unreal_private_text.py takes them out.

Usage: python Tools/Test-UnrealAssetVersions.py [repository root]
"""
import getpass
import json
import re
import subprocess
import sys
from pathlib import Path

from liberatools.unreal_private_text import private_text, without_private_text

PACKAGE_TAG = b"\xc1\x83\x2a\x9e"  # 0x9E2A83C1, little endian
BRANCH = re.compile(rb"\+\+UE(\d+)\+Release-(\d+)\.(\d+)")
# The summary (and with it the saved engine version) sits at the start of the file.
HEADER_BYTES = 1 << 20


def saved_versions(data):
    """Returns the (major, minor) engine versions named in a package header, or None when it is not a package."""
    if not data.startswith(PACKAGE_TAG):
        return None
    return sorted({(int(match.group(2)), int(match.group(3))) for match in BRANCH.finditer(data[:HEADER_BYTES])})


def self_test():
    header = PACKAGE_TAG + b"\x00" * 40 + b"\x12\x00\x00\x00++UE5+Release-5.8\x00" + b"\x00" * 8 + b"++UE5+Release-5.9\x00"
    assert saved_versions(header) == [(5, 8), (5, 9)], saved_versions(header)
    assert saved_versions(b"not a package") is None
    assert saved_versions(PACKAGE_TAG + b"++UE5+Main\x00") == []

    imported = b'\x40\x00\x00\x00[{ "RelativeFilename" : "C:/work/some one/Figure.glb", "Timestamp" : "1" }]\x00'
    author = b"\x1a\x00\x00\x00MovieSceneMetaData_Author\x00\x08\x00\x00\x00someone\x00"
    assert len(private_text(imported, [])) == 1 and len(private_text(author, [])) == 1 and private_text(b"by SomeOne", ["someone"])
    for private in (imported, author):
        cleaned = without_private_text(private, "someone")
        assert len(cleaned) == len(private) and not private_text(cleaned, ["someone"]), cleaned
    assert b'"RelativeFilename" : "Figure.glb"' in without_private_text(imported, "someone")


def main():
    self_test()
    root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent)
    compatibility = json.loads((root / "SDK/compatibility.json").read_text(encoding="utf-8"))
    supported = sorted(tuple(int(part) for part in version.split(".")) for version in compatibility["unreal"]["supportedVersions"])
    oldest = supported[0]
    listed = subprocess.run(["git", "-C", str(root), "ls-files", "*.uasset", "*.umap"],
                            check=True, capture_output=True, text=True).stdout.split()
    problems, private = [], []
    words = [user] if len(user := getpass.getuser()) > 3 else []
    for relative in listed:
        data = (root / relative).read_bytes()
        versions = saved_versions(data[:HEADER_BYTES])
        private += [f"{relative}: {text}" for text in private_text(data, words)]
        if versions is None:
            problems.append(f"{relative}: not an Unreal package (no package tag)")
        elif not versions:
            problems.append(f"{relative}: names no release engine version (saved by a source build?)")
        elif versions[-1] > oldest:
            names = ", ".join(f"{major}.{minor}" for major, minor in versions)
            problems.append(f"{relative}: saved by UE {names}, newer than the oldest supported UE {oldest[0]}.{oldest[1]}")
    if problems:
        print(f"Unreal assets must be saved by the oldest supported Unreal ({oldest[0]}.{oldest[1]}); regenerate them "
              "with that engine (liberafx-cross-engine-feature, Unreal):")
        for problem in problems:
            print("  " + problem)
    if private:
        print("Unreal assets must not tell on which machine they were made (Tools/liberatools/unreal_private_text.py):")
        for problem in private:
            print("  " + problem)
    if problems or private:
        return 1
    print(f"OK: {len(listed)} committed Unreal assets, all saved by UE {oldest[0]}.{oldest[1]} or older.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
