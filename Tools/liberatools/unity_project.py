"""The Unity project the verifications run in: which editor, which packages, and the repository's package staged into it."""
import ctypes
import json
import os
import re
import shutil
from pathlib import Path

from . import files, paths, processes

URP = 'com.unity.render-pipelines.universal'
TIMELINE = 'com.unity.timeline'
_VERSION = r'\d{4}\.\d+\.\d+[abfpx]\d+'


def read_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding='utf-8-sig'))


def write_json(path: Path, value: dict) -> None:
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


# --- The editor and its packages ---------------------------------------------------------------------------------
def _product_version(program: Path) -> str:
    """The product version in a Windows program's file properties."""
    if not processes.WINDOWS:
        return ''
    version = ctypes.WinDLL('version')
    size = version.GetFileVersionInfoSizeW(str(program), None)
    data = ctypes.create_string_buffer(size or 1)
    value, length = ctypes.c_void_p(), ctypes.c_uint()
    if not size or not version.GetFileVersionInfoW(str(program), 0, size, data):
        return ''
    if not version.VerQueryValueW(data, r'\VarFileInfo\Translation', ctypes.byref(value), ctypes.byref(length)) or length.value < 4:
        return ''
    language, page = ctypes.cast(value, ctypes.POINTER(ctypes.c_ushort))[:2]
    name = rf'\StringFileInfo\{language:04x}{page:04x}\ProductVersion'
    if not version.VerQueryValueW(data, name, ctypes.byref(value), ctypes.byref(length)) or not length.value:
        return ''
    return ctypes.wstring_at(value)


def editor_version(unity_exe: Path) -> str:
    """From the Hub path (.../Editor/6000.3.30f1/Editor/Unity.exe), else the program's product version, else ''."""
    if match := re.search(rf'[\\/]({_VERSION})[\\/]', str(unity_exe)):
        return match[1]
    match = re.match(_VERSION, _product_version(unity_exe))
    return match[0] if match else ''


def hub_folder() -> Path:
    """Where the Hub installs editors, one folder per version."""
    if processes.WINDOWS:
        return Path(os.environ.get('ProgramFiles', 'C:/Program Files')) / 'Unity/Hub/Editor'
    return Path('/Applications/Unity/Hub/Editor') if processes.MAC else Path.home() / 'Unity/Hub/Editor'


def editor_data(editor: str) -> Path:
    """What an editor installed by the Hub brings along: its assemblies, compiler and packages."""
    return hub_folder() / editor / ('Unity.app/Contents' if processes.MAC else 'Editor/Data')


def editor_program(editor: str) -> Path:
    folder = hub_folder() / editor
    return folder / ('Unity.app/Contents/MacOS/Unity' if processes.MAC else 'Editor/Unity.exe' if processes.WINDOWS else 'Editor/Unity')


def added_packages(editor: str) -> dict[str, str]:
    """The packages the verifications need beyond a new project's defaults (stage-unity says why)."""
    packages = {'com.unity.splines': '2.9.2'}
    listed = editor_data(editor) / 'Resources/PackageManager/Editor/manifest.json'
    if editor and listed.is_file() and (timeline := read_json(listed).get('packages', {}).get(TIMELINE)):
        packages[TIMELINE] = timeline['version']
    urp = editor_data(editor) / 'Resources/PackageManager/BuiltInPackages' / URP / 'package.json'
    if editor and urp.is_file():
        packages[URP] = read_json(urp)['version']
    return packages


def project_version(project: Path) -> str:
    """The editor version the project was last opened with, '' when it does not say."""
    path = project / 'ProjectSettings/ProjectVersion.txt'
    match = re.search(r'^m_EditorVersion:\s*(\S+)', path.read_text(encoding='utf-8-sig'), re.MULTILINE) if path.is_file() else None
    return match[1] if match else ''


def shader_compiler_time() -> dict[str, str]:
    """Unity stops compiling a shader after 10 minutes. The Simulate kernel comes near that with FXC, and on a busy machine over
    it. The run's own time limit still ends a compiler that hangs."""
    name = 'UNITY_SHADER_COMPILER_TASK_TIMEOUT_MINUTES'
    return {name: os.environ.get(name) or '45'}


def batch_arguments(project: Path, method: str, major: int, draws: bool = False, graphics: bool | str = True) -> list[str]:
    """The arguments of a Unity process that runs one method on a project. A method that draws gets the built-in pipeline
    back on Unity 7000+, where it is off by default. Without graphics it runs as a server does, with no graphics device.
    graphics is a name such as d3d12 for a method that needs another graphics API than Direct3D 11."""
    arguments = ['-batchmode', '-projectPath', str(project)]
    if not graphics:
        arguments.append('-nographics')
    elif processes.WINDOWS:
        arguments.append(f"-force-{graphics if isinstance(graphics, str) else 'd3d11'}")
    arguments += ['-executeMethod', method]
    return arguments + (['-enable-builtin-rp-fallback'] if draws and major >= 7000 else [])


def copy_library(source: Path, target: Path) -> None:
    """Copies the Library of one project into another. Unity's build graph (Library/Bee/*.dag*) stays out: it names the pipe of
    the assembly post-processor, which has the project's path in its name, and the first compilation in the copy would wait for
    the other project's pipe for 60 seconds. Unity writes a new graph in under a second; what was compiled is kept."""
    graphs = [f'Bee/{file.name}' for file in (source / 'Bee').glob('*.dag*')]
    files.copy_tree(source, target, skip=tuple(graphs))


# --- Staging -----------------------------------------------------------------------------------------------------
def stage_package(repo: Path, project: Path, native_library: Path | None) -> None:
    """Copies the repository's Unity package into an isolated project, with the packages and settings the checks need."""
    source, target = repo / 'Plugins/Unity', project / 'Assets/LiberaFx'
    # Tracked .meta files carry fixed GUIDs and must come along; build outputs must not.
    files.sync_tree(source, target, skip_folders=('bin', 'obj'), skip_files=('*.csproj', 'package.json'))
    for stale in ('Tests/bin', 'Tests/obj'):
        files.remove_tree(target / stale)
    removed = _remove_stale(source, target)
    if removed:
        print(f'Removed {removed} stale file(s) or folder(s) from {target}')
    _add_packages(project)
    _set_linear_colour(project)
    if native_library:
        _copy_native(native_library, project)
    print(f'Staged {source} -> {target}')


def _remove_stale(source: Path, target: Path) -> int:
    """Removes what was deleted or renamed in the repository: a file whose source is gone, and a .meta whose asset is gone.
    Unity writes the untracked .meta files itself, so those stay while their asset exists (deleting them would change GUIDs
    and reimport everything)."""
    removed = 0
    for folder, _, names in os.walk(target, topdown=False):
        here = Path(folder)
        inside = here.relative_to(target)
        for name in names:
            if (source / inside / name).exists() or name.endswith('.meta') and (source / inside / name.removesuffix('.meta')).exists():
                continue
            files.remove_file(here / name)
            print(f'  removed {inside / name}')
            removed += 1
        if here != target and not (source / inside).exists() and not any(here.iterdir()):
            here.rmdir()
            print(f'  removed empty folder {inside}')
            removed += 1
    return removed


def _add_packages(project: Path) -> None:
    """Packages the verifications need beyond a new project's defaults. Engine Spline Point Sets (#105) compile only with
    com.unity.splines (LIBERA_UNITY_SPLINES); without it Tests/Engines/point_set_engine_spline.py fails. 2.9.2 ships with the
    Unity 6.3 and 7.0 editors, so it resolves offline. The decal and soft-particle visual check
    (LiberaVisualDecalSoftVerification, #175) builds a URP asset with a Decal feature (LiberaVisualScene.CreateUrp) and needs
    com.unity.render-pipelines.universal; installing it does not switch the project to URP. Its version is the one built into
    the project's editor (6.3: 17.3.0, 7.0: 17.7.0), read from the Hub install, so it resolves offline. The Timeline track
    (#370, LiberaClipVerification) needs com.unity.timeline, in the version the editor brings along. An entry the project
    already has is left alone."""
    path = project / 'Packages/manifest.json'
    if not path.is_file():
        return
    version, manifest = project_version(project), read_json(path)
    packages = added_packages(version)
    if URP not in packages:
        print(f"URP not added: no built-in {URP} for editor '{version}' (the decal visual check will fail)")
    present = manifest.setdefault('dependencies', {})
    added = {name: number for name, number in packages.items() if name not in present}
    if added:
        present.update(added)
        write_json(path, manifest)
        print('Added to Packages/manifest.json: ' + ', '.join(f'{name}@{number}' for name, number in added.items()))


def _set_linear_colour(project: Path) -> None:
    """#282: Linear colour space, as a URP project made from Unity's templates. A project made with -createProject is Gamma,
    and there every LIBERA FX colour (linear) shows unconverted, darker than in Unreal and Godot. Switching an existing
    project reimports its textures once."""
    path = project / 'ProjectSettings/ProjectSettings.asset'
    if not path.is_file():
        return
    text = path.read_bytes()
    if b'm_ActiveColorSpace: 0' in text:
        path.write_bytes(text.replace(b'm_ActiveColorSpace: 0', b'm_ActiveColorSpace: 1'))
        print('Set the project to Linear colour space')


def _copy_native(library: Path, project: Path) -> None:
    """Always under the name the bindings load (liberafx_native), whatever the source file is called."""
    plugins = project / 'Assets/Plugins/x86_64'
    plugins.mkdir(parents=True, exist_ok=True)
    name = 'liberafx_native.dll' if processes.WINDOWS else 'libliberafx_native.dylib' if processes.MAC else 'libliberafx_native.so'
    shutil.copy2(library, plugins / name)
    # #574: the live preview library, built beside it, with the .meta that keeps it out of players.
    name = processes.library_name('liberafx_live_preview')
    if (preview := library.with_name(name)).is_file():
        shutil.copy2(preview, plugins / name)
        shutil.copy2(paths.REPOSITORY / f'Tools/Packaging/Unity/{name}.meta', plugins / f'{name}.meta')
