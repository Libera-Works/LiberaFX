"""Exports a small Godot game as one ships it, starts it, and checks that every effect in it is seen.

  python Tools/Test-GodotFinishedGame.py --godot-exe <Godot console.exe> --converter <LiberaFxConverter.exe> --output G:/gg
      (--plugin <liberafx of a release> | --library <liberafx_godot.dll, built without test hooks>) [--renderers forward_plus,mobile,gl_compatibility,headless]

A new project gets the plugin as a user installs it, a scene with one effect for each kind of renderer (Tools/FinishedGame/shots.json)
and an export preset as Godot makes it. It is exported for release (template_release) with a .pck beside the program, and that game runs
with every renderer and without a screen. Its pictures are compared with the project started from the editor's program. Pictures and
logs: <output>/pictures, <output>/logs; <output>/pictures/godot.png shows all of them. The export templates of this Godot must be
installed. --exports-only starts no game and opens no window: it exports a small scene with the connection to the LIBERA FX editor, for
release and for debug, and looks which library of the plugin is in each (#574). For the release checklist, not for every landing: about 5 minutes. Run it below Invoke-WithEngineLock.py --engine godot."""
import argparse
import json
import re
import sys
from pathlib import Path

from liberatools import crash_dialogs, engine_run, files, finished_game, processes
from liberatools.engine_run import RunError
from liberatools.packaging import PackagingFailed

LIBRARIES = {'release': 'liberafx_godot.release.dll', 'debug': 'liberafx_godot.dll'}   # only the second has the parts for development
DEVELOPMENT = (b'LiberaPreviewConnection', b'LiberaFxDebugPlayer')   # classes of the parts for development
PREVIEW_SCENE = '''[gd_scene format=3]
[ext_resource type="Script" path="res://addons/liberafx/liberafx_live_preview.gd" id="preview"]
[node name="Game" type="Node3D"]
[node name="Effect" type="LiberaFxEffect" parent="."]
[node name="Preview" type="Node" parent="."]
script = ExtResource("preview")
'''
LOADED = '''extends SceneTree
func _init() -> void:
	print("the editor's program has the live preview: ", ClassDB.class_exists(&"LiberaPreviewConnection"), ", debug: ", OS.has_feature("debug"))
	quit()
'''
STORE = '''extends SceneTree
func _init() -> void:
	DirAccess.make_dir_absolute("res://stored")
	for file: String in DirAccess.get_files_at("res://effects"):
		if file.ends_with(".lfxp"):
			var error := ResourceSaver.save(load("res://effects/" + file), "res://stored/" + file.get_basename() + ".res")
			if error != OK:
				printerr("ERROR: %s cannot be stored: %d" % [file, error])
	quit()
'''
RENDERERS = ('forward_plus', 'mobile', 'gl_compatibility', 'headless')
PRESET = '''[preset.0]
name="Windows Desktop"
platform="Windows Desktop"
runnable=true
export_filter="all_resources"
include_filter=""
exclude_filter=""
export_path=""
[preset.0.options]
binary_format/embed_pck=false
binary_format/architecture="x86_64"
'''
PROJECT = '''config_version=5
[application]
config/name="Finished Game"
run/main_scene="res://main.tscn"
[display]
window/size/viewport_width=960
window/size/viewport_height=540
window/vsync/vsync_mode=0
[editor_plugins]
enabled=PackedStringArray("res://addons/liberafx/plugin.cfg")
'''


def scene(shots: list[dict]) -> str:
    """main.tscn: a camera, a sun, a ground and a wall of squares, the Controller, and one player for each shot."""
    names = list(dict.fromkeys(shot['name'] for shot in shots))
    text = '[gd_scene format=3]\n[ext_resource type="Script" path="res://finished_game.gd" id="game"]\n'
    text += ''.join(f'[ext_resource type="Resource" path="res://effects/{name}.godot.lfxp" id="{name}"]\n' for name in names)
    text += '''[sub_resource type="Gradient" id="tones"]
interpolation_mode = 1
offsets = PackedFloat32Array(0, 0.5)
colors = PackedColorArray(0.30, 0.31, 0.33, 1, 0.24, 0.25, 0.27, 1)
[sub_resource type="GradientTexture2D" id="stripes"]
gradient = SubResource("tones")
width = 64
height = 64
[sub_resource type="StandardMaterial3D" id="squares"]
albedo_texture = SubResource("stripes")
uv1_scale = Vector3(30, 30, 1)
[sub_resource type="PlaneMesh" id="plane"]
material = SubResource("squares")
size = Vector2(60, 60)
[sub_resource type="Environment" id="world"]
background_mode = 1
background_color = Color(0.2, 0.21, 0.24, 1)
ambient_light_source = 2
ambient_light_color = Color(1, 1, 1, 1)
ambient_light_energy = 0.35
[node name="Game" type="Node3D"]
script = ExtResource("game")
'''
    text += f'shots = {json.dumps(json.dumps(shots), ensure_ascii=False)}\n'
    text += '''[node name="World" type="WorldEnvironment" parent="."]
environment = SubResource("world")
[node name="Sun" type="DirectionalLight3D" parent="."]
rotation_degrees = Vector3(-50, -30, 0)
[node name="Camera" type="Camera3D" parent="."]
fov = 45.0
[node name="Ground" type="MeshInstance3D" parent="."]
mesh = SubResource("plane")
[node name="Wall" type="MeshInstance3D" parent="."]
transform = Transform3D(1, 0, 0, 0, 0, -1, 0, 1, 0, 0, 0, -5)
mesh = SubResource("plane")
[node name="Controller" type="LiberaPostProcessController" parent="."]
[node name="Effects" type="Node3D" parent="."]
'''
    for shot in shots:
        limited = shot.get('profile')
        text += f'[node name="{shot["name"]}{"-limited" if limited else ""}" type="LiberaFxEffect" parent="Effects"]\npackage = ExtResource("{shot["name"]}")\n'
        text += f'position = Vector3(0, {shot.get("lift", 0)}, 0)\n'
        text += 'autoplay = false\noverride_seed = true\nseed = 1\n' + (f'runtime_profile = "res://{finished_game.PROFILE}"\n' if limited else '')
    return text


def make_project(options, folder: Path) -> None:
    engine_run.new_folder(folder)
    finished_game.install_plugin('Godot', options, folder / 'addons/liberafx')
    finished_game.convert_effects(options.converter, 'Godot', options.output, folder / 'effects')
    for name, text in {'project.godot': PROJECT, 'export_presets.cfg': PRESET, 'main.tscn': scene(finished_game.shots())}.items():
        (folder / name).write_text(text, encoding='utf-8', newline='\n')
    for source, name in ((finished_game.FOLDER / 'Godot/finished_game.gd', 'finished_game.gd'), (finished_game.FOLDER / finished_game.PROFILE, finished_game.PROFILE)):
        (folder / name).write_bytes(source.read_bytes())


def runtime_alone(project: Path, godot) -> None:
    """Takes the editor's scripts and the debug library out of the project's plugin (docs/design/foundation-2.md 2.6). The effects stay as Godot's
    own resources: Godot no longer loads what an importer made when the importer is gone."""
    (project / 'store.gd').write_text(STORE, encoding='utf-8', newline='\n')
    if faults := godot('store', '--path', str(project), '--script', 'res://store.gd'):
        raise RunError('\n'.join(faults))
    for file in [*project.glob('store.gd*'), *(project / 'effects').glob('*.lfxp'), *(project / 'effects').glob('*.lfxp.import')]:
        files.remove_file(file)
    main = project / 'main.tscn'
    main.write_text(re.sub(r'res://effects/([^"]*)\.lfxp"', r'res://stored/\1.res"', main.read_text('utf-8')), encoding='utf-8', newline='\n')
    plugin = project / 'addons/liberafx'
    gone = finished_game.take_out('Godot', plugin)
    names = plugin / 'liberafx.gdextension'   # Godot's editor loads a library to export the scene: the one of finished games then
    names.write_text(re.sub(r'(windows\.debug\S* = "\S*?)\.dll"', r'\1.release.dll"', names.read_text('utf-8')), encoding='utf-8', newline='\n')
    settings, preset = project / 'project.godot', project / 'export_presets.cfg'
    settings.write_text(settings.read_text('utf-8').split('[editor_plugins]')[0], encoding='utf-8', newline='\n')
    # The export plugin adds the profile, also when the preset does not name it.
    preset.write_text(preset.read_text('utf-8').replace('include_filter=""', 'include_filter="*.lfxprofile"'), encoding='utf-8', newline='\n')
    print(f'  the plugin without {gone} files of its editor and development parts')


class Runs:
    def __init__(self, options):
        self.options, self.logs, self.pictures = options, options.output / 'logs', options.output / 'pictures'
        self.shown: dict[str, Path] = {}

    def errors(self, log: Path) -> list[str]:
        text = files.read_text(log) if log.exists() else ''
        return [f'the log: {line.strip()}' for line in dict.fromkeys(re.findall(r'^.*(?:ERROR:|FAIL).*$', text, re.MULTILINE))][:12]

    def godot(self, name: str, *arguments: str, minutes: float = 15, window: bool = False) -> list[str]:
        """An editor's step; what went wrong."""
        log = self.logs / f'{name}.log'
        log.unlink(missing_ok=True)
        ended = finished_game.run([str(self.options.godot_exe), *([] if window else ['--headless']), *arguments], log, minutes, window=window)
        faults = self.errors(log)
        if not ended.passed:
            raise RunError(f'Godot: {name}: {ended.why or ended.text()}; {log}\n' + '\n'.join(faults))
        return faults

    def play(self, title: str, program: list[str], renderer: str, reference: str = '') -> bool:
        folder, log = engine_run.new_folder(self.pictures / title), self.logs / f'{title}.log'
        log.unlink(missing_ok=True)
        how = ['--headless'] if renderer == 'headless' else ['--rendering-method', renderer]
        ended = finished_game.run([*program, *how, '--fixed-fps', '60', '--', str(folder)], log, 10, window=renderer != 'headless')
        if not ended.passed or not (folder / 'results.json').is_file():
            return finished_game.report(title, [f'the game ended with {ended.why or ended.text()}; {log}', *self.errors(log)], [])
        results = json.loads((folder / 'results.json').read_text('utf-8'))
        unseen, known = (), ''
        if renderer == 'gl_compatibility':
            unseen, known = tuple(shot['name'] for shot in finished_game.shots() if shot.get('compute')), r'They need the Forward\+ or Mobile renderer'
        if renderer == 'headless':
            known = 'There is no graphics device, so these values from the GPU stay empty'
        faults, lines = finished_game.look(folder, self.pictures / reference if reference else None, unseen=unseen, known=known)
        if reference and not (results['template'] and results['release']):
            faults.insert(0, 'it is not a release game')
        if renderer != 'headless':
            self.shown[title] = folder
            if results['renderer'] != renderer:
                faults.insert(0, f"it draws with {results['renderer']}")
        return finished_game.report(f"{title}: {results['engine']}, {results['renderer']}", faults, lines)


def exports_only(options, project: Path, runs: Runs) -> bool:
    engine_run.new_folder(project)
    finished_game.install_plugin('Godot', options, project / 'addons/liberafx')
    for name, text in {'project.godot': PROJECT, 'export_presets.cfg': PRESET, 'main.tscn': PREVIEW_SCENE, 'loaded.gd': LOADED}.items():
        (project / name).write_text(text, encoding='utf-8', newline='\n')
    good = finished_game.report('import', runs.godot('import', '--path', str(project), '--import'), [])
    faults = runs.godot('loaded', '--path', str(project), '--script', 'res://loaded.gd')
    if "the editor's program has the live preview: true, debug: true" not in files.read_text(runs.logs / 'loaded.log'):
        faults.append("the editor's program does not load the library with the live preview")
    good &= finished_game.report('the editor', faults, [])
    for kind, wanted in LIBRARIES.items():
        program = engine_run.new_folder(options.output / f'game-{kind}') / 'Game.exe'
        faults = runs.godot(f'export-{kind}', '--path', str(project), f'--export-{kind}', 'Windows Desktop', str(program))
        there = {file.name: [name in file.read_bytes() for name in DEVELOPMENT] for file in program.parent.glob('liberafx_godot*')}
        if not program.is_file():
            faults.append('there is no game')
        if there != {wanted: [kind == 'debug'] * len(DEVELOPMENT)}:
            faults.append(f'it has these libraries of the plugin, with the live preview and the debug player or not: {there}')
        good &= finished_game.report(f'export for {kind}', faults, [f'{name}, {"with" if any(found) else "without"} the parts for development' for name, found in there.items()])
    return good


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--godot-exe', type=files.full_path, required=True)
    finished_game.arguments(parser, 'Godot', processes.library_name('liberafx_godot'))
    parser.add_argument('--renderers', default=','.join(RENDERERS))
    parser.add_argument('--exports-only', action='store_true', help='export for release and debug without a window, look at the libraries, start no game')
    parser.add_argument('--runtime-only', action='store_true', help=finished_game.RUNTIME_ONLY)
    options = parser.parse_args()
    crash_dialogs.disable_crash_dialogs()
    if not options.exports_only:
        finished_game.start(options)
    (options.output / 'logs').mkdir(parents=True, exist_ok=True)
    project, runs, good = options.output / 'project', Runs(options), True
    with processes.children_end_with_me():
        try:
            if options.exports_only:
                return 0 if exports_only(options, project, runs) else 1
            make_project(options, project)
            # With a window, as in the editor: without one no Procedural Texture gets its file, and Compatibility needs those.
            faults = runs.godot('import', '--path', str(project), '--import', window=True)
            renderers = engine_run.split_names(options.renderers)
            for renderer in renderers:
                if renderer != 'headless':
                    good &= runs.play(f'editor-{renderer}', [str(options.godot_exe), '--path', str(project)], renderer)
            if options.runtime_only:
                runtime_alone(project, runs.godot)
            program = engine_run.new_folder(options.output / 'game') / 'Game.exe'
            faults += runs.godot('export', '--path', str(project), '--export-release', 'Windows Desktop', str(program))
            made = sorted(f'{file.name} {file.stat().st_size // 1024} KB' for file in program.parent.iterdir())
            if not program.is_file():
                faults.append('there is no game')
            if [file.name for file in program.parent.glob('liberafx_godot*.dll')] != ['liberafx_godot.release.dll']:
                faults.append('the library of the plugin for release exports, and it alone, is not beside the game')
            good &= finished_game.report('export', faults, made)
            for renderer in renderers:
                good &= runs.play(f'game-{renderer}', [str(program)], renderer, f'editor-{renderer}')
        except (RunError, PackagingFailed) as error:
            print(f'FAIL: {error}')
            good = False
        if runs.shown:
            finished_game.sheet(runs.shown, runs.pictures / 'godot.png')
    return 0 if good else 1


if __name__ == '__main__':
    sys.exit(main())
