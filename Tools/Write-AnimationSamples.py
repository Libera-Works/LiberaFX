#!/usr/bin/env python3
"""Writes the samples for effects in animations (#287) of Godot and Unity into their plugins. Unreal's: Tools/Write-UnrealClipSample.py.

Both show the same: the humanoid walks with dust at every landing of a foot, then it strikes with a trail on the blade. When that happens stands
in one place, Tools/HumanoidModel/events.py, and comes here in the extras of Humanoid.glb.

  python Tools/Write-AnimationSamples.py --engine godot --packages <dir> --engine-exe <Godot> --build-dir <dir> --work <empty dir>
  python Tools/Write-AnimationSamples.py --engine unity --packages <dir> --engine-exe <Unity> --project <dir> --models <dir>

--packages: SwordTrail.<engine>.lfxp and FootstepDust.<engine>.lfxp, as LiberaFxConverter batch writes them from Editor/Assets/Samples.
--build-dir: the build folder of the GDExtension.
--project: a Unity project with this plugin, as Tools/liberatools/unity_project.py makes it, and with Timeline.
--models: Humanoid.fbx and Ground.fbx of Tools/Write-HumanoidModel.py.
Start it with Tools/Invoke-WithEngineLock.py. Run it again when the figure, the two effects or the package format change.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

from liberatools import engine_run, files, packaging, paths

GODOT = paths.REPOSITORY / 'Plugins/Godot'
GODOT_SAMPLE = 'samples/animations'
UNITY_SAMPLE = paths.REPOSITORY / 'Plugins/Unity/Samples~/EffectsInAnimations'
EFFECTS = ('SwordTrail.lfxp', 'FootstepDust.lfxp')
FIGURE = paths.REPOSITORY / 'Editor/Assets/Samples/Humanoid.glb'
SECONDS = 600

# What differs from Godot's own choice: the script that adds the tracks, and every frame of the 60 a second, for the blade is fast.
FIGURE_IMPORT = '''[remap]

importer="scene"
importer_version=1
type="PackedScene"

[params]

nodes/root_type=""
nodes/root_name="Humanoid"
animation/import=true
animation/fps=60
import_script/path="res://addons/liberafx/samples/animations/humanoid_import.gd"
'''


def stage_godot(project: Path, build: Path) -> Path:
    """A Godot project with the add-on as users have it, enabled. Returns the folder of the sample in it."""
    addon = project / 'addons/liberafx'
    for item in packaging.COPY_READY['Godot'].items:
        source, target = GODOT / item, addon / item
        target.parent.mkdir(parents=True, exist_ok=True)
        if source.is_dir():
            shutil.copytree(source, target)
        elif source.exists():
            shutil.copy2(source, target)
    library = max(build.rglob('*liberafx_godot.dll'), key=lambda file: file.stat().st_mtime, default=None)
    if not library:
        raise engine_run.RunError(f'There is no GDExtension under {build}.')
    (addon / 'bin').mkdir()
    shutil.copy2(library, addon / 'bin')
    shutil.copy2(GODOT / 'liberafx.gdextension', addon)
    (project / 'project.godot').write_text('config_version=5\n[application]\nconfig/name="LIBERA FX samples"\n'
        '[editor_plugins]\nenabled=PackedStringArray("res://addons/liberafx/plugin.cfg")\n', 'utf-8')
    return addon / GODOT_SAMPLE


def run(command: list, purpose: str, **variables: str) -> str:
    done = subprocess.run([str(word) for word in command], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=SECONDS, env={**os.environ, **variables})
    print(done.stdout + done.stderr)
    if done.returncode:
        raise engine_run.RunError(f'{purpose}: exit {done.returncode}.')
    return done.stdout


def copy_effects(options: argparse.Namespace, folder: Path) -> None:
    for effect in EFFECTS:
        shutil.copy2(options.packages / effect.replace('.', f'.{options.engine}.'), folder / effect)


def write_godot(options: argparse.Namespace) -> None:
    engine_run.new_folder(options.work)
    sample = stage_godot(options.work, options.build_dir)
    sample.mkdir(parents=True, exist_ok=True)
    copy_effects(options, sample)
    shutil.copy2(FIGURE, sample)
    (sample / 'Humanoid.glb.import').write_text(FIGURE_IMPORT, 'utf-8', newline='\n')
    shutil.copy2(paths.REPOSITORY / 'Tools/write-godot-animation-sample.gd', options.work / 'write.gd')
    godot = [options.engine_exe, '--headless', '--path', options.work]
    run([*godot, '--import'], 'The import')
    if 'WRITTEN' not in run([*godot, '--script', 'res://write.gd'], 'The scene'):
        raise engine_run.RunError('The scene was not written.')
    target = GODOT / GODOT_SAMPLE
    for name in ('Humanoid.glb', 'Humanoid.glb.import', *EFFECTS, 'effects_in_animations.tscn', 'humanoid_import.gd.uid'):
        shutil.copy2(sample / name, target / name)
        print(f'{name}: {(target / name).stat().st_size / 1024:.0f} KB')


def write_unity(options: argparse.Namespace) -> None:
    folder = options.project / 'Assets/EffectsInAnimations'
    files.remove_tree(folder)
    # The GUIDs stay the ones of the files that are there.
    shutil.copytree(UNITY_SAMPLE, folder) if UNITY_SAMPLE.exists() else folder.mkdir(parents=True)
    copy_effects(options, folder)
    for model in ('Humanoid.fbx', 'Ground.fbx'):
        shutil.copy2(options.models / model, folder)
    run([options.engine_exe, '-batchmode', '-projectPath', options.project, '-executeMethod', 'LiberaFx.Unity.Editor.LiberaAnimationSampleWriter.Write',
         '-logFile', '-'], 'Unity', LIBERAFX_HUMANOID=str(FIGURE))
    files.remove_tree(UNITY_SAMPLE)
    shutil.copytree(folder, UNITY_SAMPLE)
    for file in sorted(UNITY_SAMPLE.iterdir()):
        print(f'{file.name}: {file.stat().st_size / 1024:.0f} KB')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--engine', choices=('godot', 'unity'), required=True)
    for name in ('packages', 'engine-exe'):
        parser.add_argument(f'--{name}', type=files.full_path, required=True)
    for name in ('build-dir', 'work', 'project', 'models'):
        parser.add_argument(f'--{name}', type=files.full_path)
    options = parser.parse_args()
    engine_run.open_output()
    needed = ('build_dir', 'work') if options.engine == 'godot' else ('project', 'models')
    if any(getattr(options, name) is None for name in needed):
        parser.error('needs ' + ' and '.join('--' + name.replace('_', '-') for name in needed))
    try:
        (write_godot if options.engine == 'godot' else write_unity)(options)
    except engine_run.RunError as error:
        print(error)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
