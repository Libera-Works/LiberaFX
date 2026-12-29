#!/usr/bin/env python3
"""Writes the Unreal sample for effects in animations (#287) into the plugin's content.

Unreal imports the figure (import-humanoid.py), then the plugin itself (-run=LiberaClipSample) adds two converted samples as notifies and makes the
level. What happens when comes from the table in Humanoid.glb (Tools/HumanoidModel/events.py). The oldest supported Unreal saves it all (#248).
Run it again when the figure, the two effects, the sample's code or the package format changes. Godot and Unity: Tools/Write-AnimationSamples.py.

  python Tools/Write-UnrealClipSample.py --plugin <built plugin> --packages <dir> [--unreal-engine-root <UE 5.8>]

--plugin: the folder LiberaRuntimeForUnreal of a package from Tools/Build-UnrealBinaryPlugin.py for that Unreal.
--packages: SwordTrail.unreal.lfxp and FootstepDust.unreal.lfxp, as LiberaFxConverter batch writes them from Editor/Assets/Samples.
"""
import argparse
import getpass
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from liberatools.unreal_private_text import without_private_text

ROOT = Path(__file__).resolve().parent.parent
PLUGIN = "LiberaRuntimeForUnreal"
SAMPLE = Path("Content/Samples/Animations")
FIGURE = ROOT / "Editor/Assets/Samples/Humanoid.glb"


def run_editor(arguments):
    """Runs the editor to its end. The shader workers of an editor that crashed or was stopped stay and keep their memory: stop its own, no other."""
    editor = subprocess.Popen(arguments)
    try:
        if editor.wait():
            sys.exit(f"The editor ended with {editor.returncode}.")
    finally:
        if editor.poll() is None:
            editor.kill()
            editor.wait()
        subprocess.run(["powershell", "-NoProfile", "-Command", "Get-CimInstance Win32_Process -Filter "
            f"\"Name='ShaderCompileWorker.exe' AND ParentProcessId={editor.pid}\" | ForEach-Object {{ Stop-Process -Id $_.ProcessId -Force -Confirm:$false }}"], check=False)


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
        project.write_text(json.dumps({"FileVersion": 3, "EngineAssociation": version, "Plugins": [{"Name": name, "Enabled": True} for name in (PLUGIN, "PythonScriptPlugin")]}), encoding="utf-8")
        plugin = project.parent / "Plugins" / PLUGIN
        shutil.copytree(options.plugin, plugin)
        shutil.rmtree(plugin / SAMPLE, ignore_errors=True)
        for effect in ("SwordTrail", "FootstepDust"):
            shutil.copy2(options.packages / f"{effect}.unreal.lfxp", project.parent / f"{effect}.lfxp")
        editor = [options.unreal_engine_root / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe", project]
        quiet = ["-unattended", "-nopause", "-nosplash", "-nullrhi", "-stdout"]
        script = ROOT / "Tools/import-humanoid.py"
        run_editor([*editor, "-run=pythonscript", f"-script={script.as_posix()} {FIGURE.as_posix()} /{PLUGIN}/Samples/Animations", *quiet])
        run_editor([*editor, "-run=LiberaClipSample", f"-Packages={project.parent}", f"-Model={FIGURE}", *quiet])
        made = sorted((plugin / SAMPLE).iterdir())
        target = ROOT / "Plugins/Unreal" / PLUGIN / SAMPLE
        shutil.rmtree(target, ignore_errors=True)
        target.mkdir(parents=True)
        for file in made:
            (target / file.name).write_bytes(without_private_text(file.read_bytes(), getpass.getuser()))
            print(f"{file.name}: {file.stat().st_size / 1024:.0f} KB")


if __name__ == "__main__":
    main()
