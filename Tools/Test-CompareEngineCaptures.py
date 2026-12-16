"""Checks Tools/Compare-EngineCaptures.py (#279) on made-up captures: identical images, a changed patch, a missing
engine, a size difference, a failed test's folder and the change since a previous run. Run by docs-links."""
import json
import os
import shutil
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))


def check(condition, message):
    if not condition:
        raise SystemExit(f"Test-CompareEngineCaptures: {message}")


def picture(path, size=(64, 32), patch=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    image = Image.new("RGB", size, (40, 40, 40))
    if patch:
        for x in range(patch[0], patch[0] + patch[2]):
            for y in range(patch[1], patch[1] + patch[3]):
                image.putpixel((x, y), (240, 40, 40))
    image.save(path)


def run(root, config, previous=""):
    command = [sys.executable, os.path.join(HERE, "Compare-EngineCaptures.py"), root, "--config", config]
    if previous:
        command += ["--previous", previous]
    result = subprocess.run(command, capture_output=True, text=True)
    check(result.returncode == 0, f"exit {result.returncode}: {result.stdout}{result.stderr}")
    with open(os.path.join(root, "diff.json"), encoding="utf-8") as stream:
        return {(row["image"], row["pair"]): row for row in json.load(stream)["rows"]}, result.stdout


def main():
    scratch_root = "G:\\libera_agent_test_work_space" if os.path.isdir("G:\\libera_agent_test_work_space") else tempfile.gettempdir()
    scratch = tempfile.mkdtemp(prefix="compare-captures-", dir=scratch_root)
    try:
        root = os.path.join(scratch, "captures")
        config = os.path.join(scratch, "pairs.json")
        with open(config, "w", encoding="utf-8") as stream:
            json.dump({"threshold": 16, "comparisons": [{
                "name": "scene", "tests": {"unreal": "U.Test", "unity": "C.Run", "godot": "smoke.forward_plus"},
                "images": {"same": "", "patch": "a note", "missing": "", "size": ""}}]}, stream)
        for engine, test in (("unreal", "U.Test"), ("unity", "C.Run"), ("godot", "FAIL_smoke.forward_plus")):
            picture(os.path.join(root, engine, test, "same.png"))
            picture(os.path.join(root, engine, test, "patch.png"), patch=(0, 0, 8, 4) if engine == "godot" else None)
            picture(os.path.join(root, engine, test, "size.png"), size=(32, 16) if engine == "unity" else (64, 32))
        picture(os.path.join(root, "unreal", "U.Test", "missing.png"))

        rows, text = run(root, config)
        same = rows[("same", "unreal-unity")]
        check(same["over"] == 0 and same["mean"] == 0 and same["max"] == 0, f"identical images do not differ: {same}")
        patch = rows[("patch", "unreal-godot")]
        check(abs(patch["over"] - 32 * 100.0 / (64 * 32)) < 0.01 and patch["max"] == 200, f"an 8 x 4 patch is 1.56 %, max 200: {patch}")
        check("failed test: godot" in patch["note"], f"a FAIL_ folder is named: {patch}")
        check(rows[("patch", "unreal-unity")]["over"] == 0, "unchanged engines do not differ")
        check(rows[("missing", "unity-godot")]["over"] is None and "no image from unity, godot" in rows[("missing", "unity-godot")]["note"], "a missing image is reported")
        check("sizes differ" in rows[("size", "unreal-unity")]["note"], "a size difference is noted")
        check(os.path.isfile(os.path.join(root, "diff", "scene", "patch", "unreal-vs-godot.png")), "the difference image is written")
        check(os.path.isfile(os.path.join(root, "diff", "scene", "patch", "godot.png")), "each engine's image is copied")
        check("| scene | patch | unreal-godot | 1.56 | new |" in text, f"the table lists the row:\n{text}")

        previous = os.path.join(scratch, "previous.json")
        shutil.copyfile(os.path.join(root, "diff.json"), previous)
        picture(os.path.join(root, "godot", "FAIL_smoke.forward_plus", "patch.png"), patch=(0, 0, 16, 8))
        rows, text = run(root, config, previous)
        check(rows[("patch", "unreal-godot")]["previousOver"] == 1.56, "the previous share is kept")
        check("| scene | patch | unreal-godot | 6.25 | +4.69 ! |" in text, f"a jump of 2 points or more is marked:\n{text}")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    print("Test-CompareEngineCaptures: OK")


if __name__ == "__main__":
    main()
