"""What a release is made of: the SDK sources of each engine, the copy-ready engine folders and the prebuilt Unreal plugin.

Nothing here publishes, commits or changes an installed project. Every output goes to a new folder outside the repository.
package_checks.py verifies the results."""
import contextlib
import dataclasses
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import uuid
import zipfile
from collections.abc import Callable, Iterator
from pathlib import Path

from . import engine_run, files, processes

PLUGIN = 'LiberaRuntimeForUnreal'
UNREAL_INSTALLER = 'Plugins/Unreal/Install-LiberaRuntimeForUnreal.py'
BUILD_VERSION = re.compile(r'[0-9]{4}\.([1-9]|1[0-2])\.[1-9][0-9]*')
ENGINES = ('Core', 'Unity', 'Unreal', 'Godot')
EPIC_GAMES = Path('C:/Program Files/Epic Games')

# What a checkout holds beside its sources.
_NOT_SOURCE_FOLDERS = {'bin', 'obj', 'binaries', 'intermediate', 'saved', '.git', 'thirdparty', '__pycache__'}
_NOT_SOURCE_SUFFIXES = {'.dll', '.pdb', '.exe', '.so', '.a', '.lib', '.dylib', '.obj', '.o', '.log', '.tmp', '.user', '.pyc'}
_EXTRA_FILES = ('LICENSE', 'Core/CMakeLists.txt', 'SDK/compatibility.json', 'docs/sdk-distribution.md', 'docs/runtime-shared-simulation.md',
                'docs/particle-performance.md')
_EXAMPLE_FILES = ('Core/examples/CustomNodes/CustomScale.json', 'Core/examples/CustomNodes/CustomScaleNode.cpp')


class PackagingFailed(Exception):
    """What the caller is told."""


def run_command(work: Callable[[], None]) -> int:
    """The exit code of a packaging command."""
    engine_run.open_output()
    try:
        work()
        return 0
    except PackagingFailed as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1


def build_version(text: str) -> str:
    """For argparse: year.month.build."""
    if not BUILD_VERSION.fullmatch(text):
        raise ValueError
    return text


# --- Files -----------------------------------------------------------------------------------------------------------------
def sha256(file: Path) -> str:
    with open(file, 'rb') as opened:
        return hashlib.file_digest(opened, 'sha256').hexdigest()


def read_json(file: Path):
    return json.loads(file.read_text(encoding='utf-8-sig'))


def write_json(file: Path, value) -> None:
    """With line feeds on every system: the same sources give the same bytes."""
    file.write_text(json.dumps(value, indent=2, ensure_ascii=False), encoding='utf-8', newline='\n')


def is_link(path: Path) -> bool:
    return path.is_symlink() or path.is_junction()


def refuse_links(path: Path) -> None:
    if link := next((place for place in (path, *path.parents) if is_link(place)), None):
        raise PackagingFailed(f'Packaging does not follow links: {link}')


def new_folder(output: Path, repository: Path) -> Path:
    """The output as a full path, when it may be made there."""
    if not output.is_absolute():
        raise PackagingFailed(f'Use an absolute output directory: {output}')
    output = files.full_path(output)
    if output.is_relative_to(files.full_path(repository)):
        raise PackagingFailed(f'The output must be outside the source repository: {output}')
    if output.exists():
        raise PackagingFailed(f'The output already exists; choose a new directory: {output}')
    if not output.parent.is_dir():
        raise PackagingFailed(f'The parent of the output must already exist: {output.parent}')
    return output


@contextlib.contextmanager
def scratch(parent: Path, prefix: str) -> Iterator[Path]:
    """A folder of our own that is gone afterwards. Its name is short: the Unreal build has a limit for the whole path."""
    folder = parent / f'{prefix}{uuid.uuid4().hex[:8]}'
    folder.mkdir(parents=True)
    try:
        yield folder
    finally:
        files.remove_tree(folder, ignore_errors=True)


def zip_folder(source: Path, target: Path, prefix: str = '') -> None:
    """Every file of the folder, and its empty folders, under prefix in a new zip. The zip is there only when it is whole."""
    start, unfinished = files.long_path(source), target.with_name(target.name + '.part')
    with zipfile.ZipFile(unfinished, 'w', zipfile.ZIP_DEFLATED, compresslevel=9, strict_timestamps=False) as archive:
        for folder, folders, names in os.walk(start):
            folders.sort()
            inside = os.path.normpath(os.path.join(prefix, os.path.relpath(folder, start)))
            if not folders and not names:
                archive.write(folder, inside)
            for name in sorted(names):
                archive.write(os.path.join(folder, name), os.path.join(inside, name))
    os.replace(unfinished, target)


# --- The SDK sources of an engine --------------------------------------------------------------------------------------------
def source_files(repository: Path, engine: str) -> list[str]:
    """The exported files, relative to the repository with forward slashes."""
    # An engine of its own also needs what the shipped plugins generate from: the changes of the screen (#526).
    own = ['Core/Shared/PostProcess', 'Core/Shared/Shaders/PostModules']
    roots = ['Core/Source', 'Core/include', *([f'Plugins/{engine}'] if engine != 'Core' else own)]
    found = [*_EXTRA_FILES, *(_EXAMPLE_FILES if engine != 'Core' else ())]
    for root in roots:
        refuse_links(repository / root)
        for folder, folders, names in os.walk(repository / root):
            folders[:] = [name for name in folders if name.lower() not in _NOT_SOURCE_FOLDERS]
            for name in folders:
                refuse_links(Path(folder, name))
            found += [Path(folder, name).relative_to(repository).as_posix() for name in names
                      if not name.startswith('.') and os.path.splitext(name)[1].lower() not in _NOT_SOURCE_SUFFIXES]
    for file in found:
        if not (repository / file).is_file():
            raise PackagingFailed(f'Missing SDK input: {file}')
        refuse_links(repository / file)
    return sorted(found, key=lambda file: (file.casefold(), file))


def _git(repository: Path, *arguments: str) -> str:
    done = subprocess.run(['git', '-C', str(repository), *arguments], capture_output=True, text=True, encoding='utf-8', errors='replace')
    if done.returncode:
        raise PackagingFailed(f"git {' '.join(arguments)} failed in {repository}: {done.stderr.strip()}")
    return done.stdout.strip()


def export_sdk(repository: Path, engine: str, output: Path, version: str | None = None, allow_dirty: bool = False) -> None:
    output = new_folder(output, repository)
    refuse_links(output.parent)
    refuse_links(repository)
    revision, dirty = _git(repository, 'rev-parse', 'HEAD'), bool(_git(repository, 'status', '--porcelain', '--untracked-files=normal'))
    if dirty and not allow_dirty:
        raise PackagingFailed('Commit source changes first, or explicitly use --allow-dirty for a local development export.')
    compatibility = read_json(repository / 'SDK/compatibility.json')
    about = {'schemaVersion': 1, 'engine': engine, 'sdkVersion': compatibility['sdkVersion'], 'sourceRevision': revision,
             'uncommittedSource': dirty, 'nativeAbi': compatibility['nativeAbi'], **({'buildVersion': version} if version else {})}
    with scratch(output.parent, '.liberafx-sdk-') as folder:
        stage, entries = Path(files.long_path(folder)), source_files(repository, engine)
        for file in entries:
            (stage / file).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(repository / file, stage / file)
        write_json(stage / 'VERSION.json', about)
        write_json(stage / 'sdk-manifest.json', {**about, 'files': [{'path': file, 'sha256': sha256(stage / file)} for file in [*entries, 'VERSION.json']]})
        folder.rename(output)
    print(f'Local {engine} SDK source export: {output}')


# --- The folders a user copies into a Unity or Godot project -----------------------------------------------------------------
@dataclasses.dataclass
class CopyReady:
    folder: str
    items: tuple[str, ...]                  # files and folders of the engine's integration
    required: dict[str, str]                # in Native/ -> in the folder
    optional: dict[str, str]                # the same, for systems whose library may be missing
    metas: bool = False                     # each library needs its .meta from Tools/Packaging/Unity
    left_out: tuple[str, ...] = ()


COPY_READY = {
    'Unity': CopyReady(
        'works.libera.liberafx', ('package.json', 'Runtime', 'Editor', 'Samples~', 'USAGE.txt', 'GPU-USAGE.txt'),
        # The live preview library is for the editor only: a game has liberafx_native alone (#574).
        {'win-x64/liberafx_native.dll': 'Runtime/Plugins/x86_64/liberafx_native.dll',
         'win-x64/liberafx_live_preview.dll': 'Editor/Plugins/x86_64/liberafx_live_preview.dll'},
        {'linux-x64/libliberafx_native.so': 'Runtime/Plugins/Linux/x86_64/libliberafx_native.so',
         'osx-arm64/libliberafx_native.dylib': 'Runtime/Plugins/macOS/libliberafx_native.dylib',
         'linux-x64/libliberafx_live_preview.so': 'Editor/Plugins/Linux/x86_64/libliberafx_live_preview.so',
         'osx-arm64/libliberafx_live_preview.dylib': 'Editor/Plugins/macOS/libliberafx_live_preview.dylib'}, metas=True, left_out=('Editor/Tests',)),
    # THIRD-PARTY-NOTICES.txt: godot-cpp is linked into bin/liberafx_godot.* (#222).
    'Godot': CopyReady(
        'liberafx', ('samples', 'USAGE.txt', 'LIVE_PREVIEW.txt', 'THIRD-PARTY-NOTICES.txt', 'plugin.cfg', 'icon.png',
                     *(f'liberafx_{name}.gd' for name in ('editor_plugin', 'import_plugin', 'bundle_import_plugin', 'library_import', 'import_record', 'texture_assets', 'export_plugin', 'package',
                                                          'record_repair', 'record_dialog', 'renderer_check', 'globals_inspector', 'preview_pictures',
                                                          'live_preview', 'package_preview', 'parameter_node', 'resource_adapter', 'statistics_overlay')),
                     *(f'shaders/{name}.gdshaderinc' for name in ('libera_color', 'libera_sprite', 'libera_metaball', 'params/exposure', 'params/lodfade', 'params/parameters')), 'shaders/post_process'),
        {'win-x64/liberafx.gdextension': 'liberafx.gdextension', 'win-x64/bin/liberafx_godot.dll': 'bin/liberafx_godot.dll',
         'win-x64/bin/liberafx_godot.release.dll': 'bin/liberafx_godot.release.dll'},   # release exports take it: no live preview (#574)
        {'linux-x64/bin/libliberafx_godot.so': 'bin/libliberafx_godot.so', 'osx-arm64/bin/libliberafx_godot.dylib': 'bin/libliberafx_godot.dylib',
         'linux-x64/bin/libliberafx_godot.release.so': 'bin/libliberafx_godot.release.so', 'osx-arm64/bin/libliberafx_godot.release.dylib': 'bin/libliberafx_godot.release.dylib'})}


def stage_copy_ready(repository: Path, engine: str, artifact: Path) -> None:
    """<artifact>/<folder> from <artifact>/Source (an export) and <artifact>/Native (the libraries of each system)."""
    artifact, wanted = Path(files.long_path(artifact)), COPY_READY[engine]
    source, native = artifact / 'Source', artifact / 'Native'
    target = artifact / wanted.folder
    if target.exists():
        raise PackagingFailed(f'The copy-ready folder already exists: {target}')
    adapter = source / f'Plugins/{engine}'
    copies = [(adapter / item, target / item) for item in wanted.items] + [(source / name, target / name) for name in ('VERSION.json', 'LICENSE')]
    for library, place in [*wanted.required.items(), *((library, place) for library, place in wanted.optional.items() if (native / library).exists())]:
        copies.append((native / library, target / place))
        if wanted.metas:
            meta = f'{Path(place).name}.meta'
            copies.append((repository / 'Tools/Packaging/Unity' / meta, (target / place).with_name(meta)))
    if missing := [str(start) for start, _ in copies if not start.exists()]:
        raise PackagingFailed(f"Missing distribution input: {', '.join(missing)}")
    for start, end in copies:
        end.parent.mkdir(parents=True, exist_ok=True)
        if start.is_dir():
            shutil.copytree(start, end, dirs_exist_ok=True)
        else:
            shutil.copy2(start, end)
    for item in wanted.left_out:
        files.remove_tree(target / item)


# --- The prebuilt Unreal plugin ------------------------------------------------------------------------------------------------
@dataclasses.dataclass
class Engine:
    """An installed Unreal Engine."""
    root: Path
    version: str      # 5.9

    @staticmethod
    def at(root: Path, version: str | None = None) -> 'Engine':
        file = root / 'Engine/Build/Build.version'
        if not file.is_file():
            raise PackagingFailed(f'There is no Unreal Engine in {root}.')
        data = read_json(file)
        return Engine(root, version or f"{data['MajorVersion']}.{data['MinorVersion']}")

    @property
    def batch_files(self) -> Path:
        return self.root / 'Engine/Build/BatchFiles'

    @property
    def build_tool(self) -> Path:
        return self.batch_files / ('Build.bat' if processes.WINDOWS else 'Mac/Build.sh' if processes.MAC else 'Linux/Build.sh')

    @property
    def automation_tool(self) -> Path:
        tool = self.batch_files / ('RunUAT.bat' if processes.WINDOWS else 'RunUAT.sh')
        if not tool.is_file():
            raise PackagingFailed(f'The Unreal Automation Tool is not at {tool}.')
        return tool


def unreal_platform() -> str:
    return 'Win64' if processes.WINDOWS else 'Mac' if processes.MAC else 'Linux'


def install_unreal_plugin(installer: Path, project: Path, *options: str) -> subprocess.CompletedProcess:
    """Runs the installer users run, with this Python."""
    return subprocess.run([sys.executable, '-B', str(installer), '--project-path', str(project), *options], stdin=subprocess.DEVNULL,
                          capture_output=True, text=True, encoding='utf-8', errors='replace')


def disable_by_default(descriptor: Path) -> None:
    """A project without code gets a game of its own only when it turns a plugin on that is off by default; otherwise Unreal packages its
    standard game, without this plugin, and that game does not start (#522). BuildPlugin removes the line, and without it a plugin of a
    project counts as on."""
    write_json(descriptor, {**read_json(descriptor), 'EnabledByDefault': False})


def build_unreal_plugin(repository: Path, output: Path, engine: Engine | None, engine_version: str, platforms: str, version: str | None = None,
                        allow_dirty: bool = False) -> Path:
    """<output>/UE<version>/LiberaRuntimeForUnreal: the plugin as the installer copies it, built with BuildPlugin. Without an
    engine it is only staged. The caller holds the compile lock for Unreal."""
    output = new_folder(output, repository)
    tool = engine.automation_tool if engine else None
    packaged = output / f'UE{engine_version}' / PLUGIN
    with scratch(output.parent, '.lfxue-') as work:
        source, project = work / 'Source', work / 'HostProject/LiberaBinaryBuild.uproject'
        export_sdk(repository, 'Unreal', source, version, allow_dirty)
        project.parent.mkdir()
        project.write_text(json.dumps({'FileVersion': 3, 'EngineAssociation': engine_version, 'Modules': []}), encoding='utf-8')
        installed = install_unreal_plugin(source / UNREAL_INSTALLER, project)
        staged = project.parent / 'Plugins' / PLUGIN
        if installed.returncode or not (staged / f'{PLUGIN}.uplugin').is_file():
            raise PackagingFailed(f'Installing the plugin failed: {(installed.stdout + installed.stderr).strip()[-2000:]}')
        packaged.parent.mkdir(parents=True)
        arguments = ['BuildPlugin', f"-Plugin={staged / f'{PLUGIN}.uplugin'}", f'-Package={packaged}', f'-TargetPlatforms={platforms}', '-Rocket']
        if tool:
            process = engine_run.start([str(tool), *arguments])
            try:
                ended = engine_run.wait(process, 0)
            except BaseException:   # interrupted: the build ends before the caller frees the lock
                processes.stop_tree(process.pid)
                raise
            if not ended.passed:
                raise PackagingFailed(f'RunUAT BuildPlugin failed: {ended.text()}')
            if not (packaged / f'{PLUGIN}.uplugin').is_file() or not (packaged / 'Binaries').is_dir():
                raise PackagingFailed(f'The prebuilt Unreal plugin is incomplete: {packaged}')
        else:
            shutil.copytree(files.long_path(staged), files.long_path(packaged))
        disable_by_default(packaged / f'{PLUGIN}.uplugin')
        write_json(packaged / 'VERSION.json', {**read_json(source / 'VERSION.json'), 'unrealEngineVersion': engine_version, 'targetPlatforms': platforms})
        shutil.copy2(source / 'LICENSE', packaged / 'LICENSE')
    if tool:
        print(f'Built the compiler-free Unreal plugin (UE{engine_version} / {platforms}): {packaged}')
    else:
        print(f"Dry run, the Unreal plugin is staged and nothing was built: {packaged}\nCommand: <UnrealEngineRoot>/Engine/Build/BatchFiles/RunUAT {' '.join(arguments)}")
    return packaged


def installed_engines(repository: Path) -> list[Engine]:
    """Every Unreal version a release supports (SDK/compatibility.json); all must be installed."""
    versions = read_json(repository / 'SDK/compatibility.json')['unreal']['supportedVersions']
    engines, missing = [], []
    for version in versions:
        try:
            engine = Engine.at(EPIC_GAMES / f'UE_{version}')
            engine.automation_tool
        except PackagingFailed:
            engine = None
        if engine and engine.version == version:
            engines.append(engine)
        else:
            missing.append(version)
    if missing:
        raise PackagingFailed(f"Unreal Engine {', '.join(missing)} not found under {EPIC_GAMES} (supported: {', '.join(versions)}); install it or pass "
                              '--unreal-engine-roots.')
    return engines


def package_unreal_releases(repository: Path, output: Path, version: str, engines: list[Engine], platforms: str, work: Path | None = None,
                            allow_dirty: bool = False) -> list[Path]:
    """One LiberaForUnreal-<version>-UE<x.y>-<platform>.zip for each engine; without engines one that is only staged (the newest
    supported version). The caller holds the compile lock for Unreal."""
    if not output.is_absolute() or files.full_path(output).is_relative_to(files.full_path(repository)):
        raise PackagingFailed(f'Use an absolute output directory outside the source repository: {output}')
    output = files.full_path(output)
    output.mkdir(parents=True, exist_ok=True)
    system = {'Win64': 'win64', 'Mac': 'macos', 'Linux': 'linux-x64'}.get(platforms, platforms.lower())
    zips = []
    for engine in engines or [None]:
        unreal = engine.version if engine else newest_supported(repository)
        with scratch(files.full_path(work or tempfile.gettempdir()), 'lfxr-') as place:
            plugin = build_unreal_plugin(repository, place / 'p', engine, unreal, platforms, version, allow_dirty)
            target = output / f'LiberaForUnreal-{version}-UE{unreal}-{system}.zip'
            zip_folder(plugin, target, PLUGIN)
        print(f'Packaged {target}')
        zips.append(target)
    return zips


def newest_supported(repository: Path) -> str:
    versions = read_json(repository / 'SDK/compatibility.json')['unreal']['supportedVersions']
    return max(versions, key=lambda version: [int(part) for part in version.split('.')])
