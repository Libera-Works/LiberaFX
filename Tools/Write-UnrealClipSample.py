#!/usr/bin/env python3
"""Writes the Unreal sample for effects in animations (#287) into the plugin's content.

The assets are made by the plugin itself (-run=LiberaClipSample) from two converted samples, with content of the engine only,
and saved by the oldest supported Unreal (#248). Run it again when the samples, the sample's code or the package format changes.

  python Tools/Write-UnrealClipSample.py --plugin <built plugin> --packages <dir> [--unreal-engine-root <UE 5.8>]

--plugin: the folder LiberaRuntimeForUnreal of a package from Tools/Build-UnrealBinaryPlugin.py for that Unreal.
--packages: SwordTrail.lfxp and FootstepDust.lfxp of `LiberaFx.Tests --particle-sample-fixtures <dir>`.
"""
import argparse
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PLUGIN = "LiberaRuntimeForUnreal"
SAMPLE = Path("Content/Samples/Animations")


def main():
    version = json.loads((ROOT / "SDK/compatibility.json").read_text(encoding="utf-8"))["unreal"]["minimumEditor"]
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--plugin", type=Path, required=True)
    parser.add_argument("--packages", type=Path, required=True)
    parser.add_argument("--unreal-engine-root", type=Path, default=Path(f"C:/Program Files/Epic Games/UE_{version}"))
    options = parser.parse_args()
    build = json.loads((options.unreal_engine_root / "Engine/Build/Build.version").read_text(encoding="utf-8"))
    if f"{build['MajorVersion']}.{build['MinorVersion']}" != version:
        sys.exit(f"Save the sample with Unreal {version}, not {build['MajorVersion']}.{build['MinorVersion']}.")

    with tempfile.TemporaryDirectory(prefix="libera-clip-sample-", ignore_cleanup_errors=True) as folder:
        project = Path(folder) / "ClipSample.uproject"
        project.write_text(json.dumps({"FileVersion": 3, "EngineAssociation": version, "Plugins": [{"Name": PLUGIN, "Enabled": True}]}), encoding="utf-8")
        plugin = project.parent / "Plugins" / PLUGIN
        shutil.copytree(options.plugin, plugin)
        shutil.rmtree(plugin / SAMPLE, ignore_errors=True)
        subprocess.run([options.unreal_engine_root / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe", project, "-run=LiberaClipSample",
            f"-Packages={options.packages.resolve()}", "-unattended", "-nopause", "-nosplash", "-nullrhi", "-stdout"], check=True)
        made = sorted((plugin / SAMPLE).iterdir())
        target = ROOT / "Plugins/Unreal" / PLUGIN / SAMPLE
        shutil.rmtree(target, ignore_errors=True)
        target.mkdir(parents=True)
        for file in made:
            shutil.copy2(file, target / file.name)
            print(f"{file.name}: {file.stat().st_size / 1024:.0f} KB")


if __name__ == "__main__":
    main()
