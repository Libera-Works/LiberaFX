"""Checks Tools/liberatools/packaging.py and package_checks.py with a small repository: what is exported, staged, refused and
noticed. No engine, no compiler; the installer and Unreal's automation tool are put in place by stand-ins."""
import contextlib
import importlib.util
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from liberatools import engine_run, files, package_checks, packaging, paths
from liberatools.packaging import PLUGIN, PackagingFailed

failures = []
COMPATIBILITY = {'sdkVersion': '0.1.0', 'nativeAbi': 1, 'unreal': {'supportedVersions': ['5.9', '5.10']}}


def check(condition, message: str) -> None:
    if not condition:
        failures.append(message)


def fails(reason: str, work, *arguments, **options) -> None:
    try:
        work(*arguments, **options)
        failures.append(f"'{reason}' is not refused.")
    except PackagingFailed as error:
        check(reason in str(error), f"Expected '{reason}', it says: {error}")


def write(root: Path, texts: dict[str, str | bytes]) -> None:
    for name, text in texts.items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_bytes(text if isinstance(text, bytes) else text.encode())


def listed(root: Path) -> set[str]:
    return {file.relative_to(root).as_posix() for file in root.rglob('*') if file.is_file()}


def git(repository: Path, *arguments: str) -> str:
    return subprocess.run(['git', '-C', str(repository), '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'core.autocrlf=false', *arguments],
                          capture_output=True, text=True, check=True).stdout.strip()


def godot_scripts() -> None:
    """One script that is not in the copy-ready addon keeps Godot from loading every script that needs it (#381)."""
    items = packaging.COPY_READY['Godot'].items
    for item in items:
        if item.endswith('.gd'):
            text = (paths.REPOSITORY / 'Plugins/Godot' / item).read_text(encoding='utf-8')
            for needed in re.findall(r'"(liberafx_\w+\.gd)"', text):
                check(needed in items or needed.endswith('_test.gd'), f'The copy-ready Godot addon misses {needed}, which {item} loads.')


def godot_version() -> None:
    """The plugin list of the engine shows the text of plugin.cfg: it names the version that the extension asks for."""
    godot = paths.REPOSITORY / 'Plugins/Godot'
    needed = re.search(r'compatibility_minimum = "([\d.]+)"', (godot / 'liberafx.gdextension').read_text(encoding='utf-8'))[1]
    said = re.search(r'^description="(.*)"', (godot / 'plugin.cfg').read_text(encoding='utf-8'), re.MULTILINE)[1]
    check(re.findall(r'\d+\.\d+', said) == [needed], f'plugin.cfg says "{said}", but liberafx.gdextension needs {needed}.')


def make_repository(root: Path) -> Path:
    unity, godot = packaging.COPY_READY['Unity'], packaging.COPY_READY['Godot']
    write(root, {
        'LICENSE': 'MIT', 'Core/CMakeLists.txt': '', 'SDK/compatibility.json': json.dumps(COMPATIBILITY), 'docs/sdk-distribution.md': '',
        'docs/runtime-shared-simulation.md': '', 'docs/particle-performance.md': '', 'Core/examples/CustomNodes/CustomScale.json': '{}',
        'Core/examples/CustomNodes/CustomScaleNode.cpp': '', 'Core/Source/LbA.cpp': 'a', 'Core/Source/Ünicode.cpp': 'u', 'Core/include/liberafx.h': 'h',
        # What a checkout has beside its sources.
        'Core/Source/bin/x.cpp': '', 'Core/Source/Obj/x.cpp': '', 'Core/Source/__pycache__/x.py': '', 'Core/Source/a.DLL': '', 'Core/Source/.hidden': '',
        'Core/tests/t.cpp': '', 'Plugins/Unity/package.json': '{"name": "works.libera.liberafx"}', 'Plugins/Unity/USAGE.txt': '',
        'Plugins/Unity/GPU-USAGE.txt': '', 'Plugins/Unity/Runtime/LiberaFx.Unity.asmdef': '{}',
        'Plugins/Unity/Editor/LiberaFx.Unity.Editor.asmdef': '{}', 'Plugins/Unity/Editor/Tests/T.cs': '', 'Plugins/Unity/Samples~/One/One.unity': '',
        packaging.UNREAL_INSTALLER: '', 'Plugins/Godot/samples/one/one.tscn': '',
        # A folder of the real addon is a folder here too.
        **{f'Plugins/Godot/{item}' + ('/one.gdshader' if (paths.REPOSITORY / 'Plugins/Godot' / item).is_dir() else ''): '' for item in godot.items if item != 'samples'},
        **{(meta := f'Tools/Packaging/Unity/{Path(place).name}.meta'): (paths.REPOSITORY / meta).read_text(encoding='utf-8') for place in (*unity.required.values(), *unity.optional.values())}})
    git(root.parent, 'init', '-q', str(root))
    git(root, 'add', '-A', '-f')
    git(root, 'commit', '-q', '-m', 'sources')
    return root


def make_link(link: Path, target: Path) -> None:
    if sys.platform == 'win32':
        import _winapi
        _winapi.CreateJunction(str(target), str(link))
    else:
        link.symlink_to(target, target_is_directory=True)


def remove_link(link: Path) -> None:
    link.rmdir() if sys.platform == 'win32' else link.unlink()


def export(repository: Path, folder: Path) -> None:
    out = folder / 'Core'
    packaging.export_sdk(repository, 'Core', out, '2026.12.3')
    always = {'LICENSE', 'Core/CMakeLists.txt', 'SDK/compatibility.json', 'docs/sdk-distribution.md', 'docs/runtime-shared-simulation.md',
              'docs/particle-performance.md', 'Core/Source/LbA.cpp', 'Core/Source/Ünicode.cpp', 'Core/include/liberafx.h'}
    check(listed(out) == always | {'VERSION.json', 'sdk-manifest.json'}, f'The Core export has {sorted(listed(out))}.')
    about = {'schemaVersion': 1, 'engine': 'Core', 'sdkVersion': '0.1.0', 'sourceRevision': git(repository, 'rev-parse', 'HEAD'), 'uncommittedSource': False,
             'nativeAbi': 1, 'buildVersion': '2026.12.3'}
    manifest = packaging.read_json(out / 'sdk-manifest.json')
    named = manifest.pop('files')
    check(packaging.read_json(out / 'VERSION.json') == about == manifest, f'VERSION.json or the manifest says: {manifest}')
    check({entry['path'] for entry in named} == always | {'VERSION.json'}, f'The manifest names {named}.')
    check(not any(sign in (out / name).read_bytes() for name in ('VERSION.json', 'sdk-manifest.json') for sign in (b'\r', b'\\')),
          'The manifest has backslashes or carriage returns.')
    check(f'{len(named)} files' in package_checks.check_artifact(out, 'Core'), 'The check does not count the files.')
    (folder / 'Unity').mkdir()
    packaging.export_sdk(repository, 'Unity', folder / 'Unity/Source')
    unity = listed(folder / 'Unity/Source')
    check({'Plugins/Unity/Editor/Tests/T.cs', 'Core/examples/CustomNodes/CustomScale.json'} < unity and not any('Godot' in name for name in unity),
          f'The Unity export has {unity}.')
    check('buildVersion' not in packaging.read_json(folder / 'Unity/Source/VERSION.json'), 'An export without a build version names one.')
    # Refusals leave nothing behind.
    before = sorted(folder.iterdir())
    fails('absolute output', packaging.export_sdk, repository, 'Core', Path('relative'))
    fails('outside the source repository', packaging.export_sdk, repository, 'Core', repository / 'out')
    fails('outside the source repository', packaging.export_sdk, repository, 'Core', folder / '..' / repository.name / 'out')
    fails('already exists', packaging.export_sdk, repository, 'Core', out)
    fails('must already exist', packaging.export_sdk, repository, 'Core', folder / 'no/out')
    link = folder.parent / 'link'
    make_link(link, folder)
    fails('does not follow links', packaging.export_sdk, repository, 'Core', link / 'out')
    remove_link(link)
    make_link(repository / 'Core/Source/linked', folder)
    fails('does not follow links', packaging.export_sdk, repository, 'Core', folder / 'out', allow_dirty=True)
    remove_link(repository / 'Core/Source/linked')
    write(repository, {'Core/Source/LbNew.cpp': ''})
    fails('Commit source changes first', packaging.export_sdk, repository, 'Core', folder / 'out')
    packaging.export_sdk(repository, 'Core', folder / 'dirty', allow_dirty=True)
    check(packaging.read_json(folder / 'dirty/VERSION.json')['uncommittedSource'] is True, 'A dirty export does not say so.')
    files.remove_tree(folder / 'dirty')
    (repository / 'Core/Source/LbNew.cpp').unlink()
    (repository / 'docs/sdk-distribution.md').unlink()
    fails('Missing SDK input: docs/sdk-distribution.md', packaging.export_sdk, repository, 'Core', folder / 'out', allow_dirty=True)
    git(repository, 'checkout', '-q', '.')
    check(sorted(folder.iterdir()) == before, f'A refused export leaves {sorted(set(folder.iterdir()) - set(before))}.')
    for text, right in (('2026.12.1', True), ('2026.13.1', False), ('2026.0.1', False), ('2026.1.01', False), ('2026.12.1\n', False), ('26.1.1', False)):
        check(bool(packaging.BUILD_VERSION.fullmatch(text)) == right, f"The build version {text!r} is {'refused' if right else 'accepted'}.")


def windows_library(*imports: str, machine=0x8664, dll=0x2000, exports=0x1100) -> bytes:
    """The smallest DLL the check reads: one section, which holds the import table."""
    section = bytearray(0x400)
    for number, name in enumerate(imports):
        struct.pack_into('<IIIII', section, 20 * number, 1, 0, 0, 0x1200 + 64 * number, 1)
        section[0x200 + 64 * number:0x200 + 64 * number + len(name)] = name.encode()
    optional = struct.pack('<H', 0x20B) + bytes(110) + struct.pack('<IIII', exports, 40, 0x1000, 20 * len(imports) + 20) + bytes(112)
    header = b'MZ' + bytes(0x3A) + struct.pack('<I', 0x40)
    header += b'PE\0\0' + struct.pack('<HHIIIHH', machine, 1, 0, 0, 0, len(optional), dll) + optional
    header += struct.pack('<8sIIII', b'.rdata', 0x400, 0x1000, 0x400, 0x400) + bytes(16)
    return header.ljust(0x400, b'\0') + bytes(section)


PREVIEW = b'libera_live_preview_create\0'   # as the name of an export stands in a library
GODOT_PREVIEW = b'LiberaPreviewConnection\0'
LINUX = b'\x7fELF\x02\x01' + bytes(10) + struct.pack('<HH', 3, 0x3E) + bytes(44)
MAC = struct.pack('<I', 0xFEEDFACF) + bytes(60)
GDEXTENSION = '''[configuration]
entry_symbol = "liberafx_godot_init"
[libraries]
windows.debug.x86_64 = "bin/liberafx_godot.dll"
linux.debug.x86_64 = "./bin/libliberafx_godot.so"
macos.debug.arm64 = "bin/libliberafx_godot.dylib"
windows.release.x86_64 = "bin/liberafx_godot.release.dll"
linux.release.x86_64 = "./bin/libliberafx_godot.release.so"
macos.release.arm64 = "bin/libliberafx_godot.release.dylib"
'''


def libraries(folder: Path) -> None:
    file = folder / 'x.dll'
    file.write_bytes(windows_library('KERNEL32.dll', 'VCRUNTIME140.dll', 'MSVCP140.dll'))
    package_checks.check_library(file)
    for what, data in {'Invalid DOS header': b'ZM', 'Invalid PE signature': b'MZ' + bytes(200), 'ends too early': windows_library()[:0x60],
                       'is not x86-64': windows_library(machine=0xAA64), 'is not a DLL': windows_library(dll=0), 'exports nothing': windows_library(exports=0),
                       "runtime 'VCRUNTIME140D.dll'": windows_library('KERNEL32.dll', 'VCRUNTIME140D.dll'), "runtime 'ucrtbased.dll'": windows_library('ucrtbased.dll'),
                       "runtime 'clang_rt.asan_dynamic-x86_64.dll'": windows_library('clang_rt.asan_dynamic-x86_64.dll')}.items():
        file.write_bytes(data)
        fails(what, package_checks.check_library, file)
    for suffix, right, what, wrong in (('.so', LINUX, 'Not a 64-bit x86 ELF', LINUX[:18] + b'\xb7' + LINUX[19:]), ('.dylib', MAC, 'Not a Mach-O', LINUX)):
        file = folder / f'x{suffix}'
        file.write_bytes(right)
        package_checks.check_library(file)
        for data in (wrong, right[:20]):
            file.write_bytes(data)
            fails(what, package_checks.check_library, file)


def copy_ready(repository: Path, folder: Path) -> None:
    unity, godot = folder / 'Unity', folder / 'Godot'

    def wrong(what: str, name: str, data: str | bytes | None, artifact: Path = unity) -> None:
        """The check names what is wrong when this file has other bytes (None: is missing)."""
        file = artifact / name
        kept = file.read_bytes() if file.exists() else None
        if data is None:
            file.unlink()
        else:
            write(artifact, {name: data})
        fails(what, package_checks.check_artifact, artifact, artifact.name)
        if kept is None:
            file.unlink()
        else:
            file.write_bytes(kept)
    inside = 'works.libera.liberafx'
    shutil.copy2(unity / 'Source/VERSION.json', unity)
    fails('liberafx_native.dll', packaging.stage_copy_ready, repository, 'Unity', unity)
    check(not (unity / inside).exists(), 'A folder that misses its library was started.')
    write(unity / 'Native', {'win-x64/liberafx_native.dll': windows_library()})
    fails('liberafx_live_preview.dll', packaging.stage_copy_ready, repository, 'Unity', unity)
    write(unity / 'Native', {'win-x64/liberafx_live_preview.dll': windows_library() + PREVIEW, 'osx-arm64/libliberafx_native.dylib': MAC})
    packaging.stage_copy_ready(repository, 'Unity', unity)
    there = listed(unity / inside)
    check(there == {'package.json', 'USAGE.txt', 'GPU-USAGE.txt', 'LICENSE', 'VERSION.json', 'Runtime/LiberaFx.Unity.asmdef', 'Editor/LiberaFx.Unity.Editor.asmdef',
                    'Samples~/One/One.unity', 'Runtime/Plugins/x86_64/liberafx_native.dll', 'Runtime/Plugins/x86_64/liberafx_native.dll.meta', 'Runtime/Plugins/macOS/libliberafx_native.dylib',
                    'Runtime/Plugins/macOS/libliberafx_native.dylib.meta', 'Editor/Plugins/x86_64/liberafx_live_preview.dll',
                    'Editor/Plugins/x86_64/liberafx_live_preview.dll.meta'}, f'The Unity folder has {sorted(there)}.')
    fails('already exists', packaging.stage_copy_ready, repository, 'Unity', unity)
    package_checks.check_artifact(unity, 'Unity')
    manifest = (unity / 'Source/sdk-manifest.json').read_text(encoding='utf-8')
    wrong('bytes of a file differ', 'Source/LICENSE', 'another')
    wrong('Missing file of the SDK manifest', 'Source/LICENSE', None)
    wrong('does not name: Core/Source/more.cpp', 'Source/Core/Source/more.cpp', '')
    wrong("is for 'Godot'", 'Source/sdk-manifest.json', manifest.replace('"engine": "Unity"', '"engine": "Godot"'))
    wrong('names no files', 'Source/sdk-manifest.json', '{"engine": "Unity", "files": []}')
    for path in ('Core\\\\CMakeLists.txt', '../VERSION.json', '/LICENSE', 'C:/LICENSE'):
        wrong('must be relative, with forward slashes', 'Source/sdk-manifest.json', manifest.replace('"LICENSE"', f'"{path}"'))
    wrong('does not match Source/sdk-manifest.json', 'VERSION.json', '{"engine": "Unity", "sourceRevision": "0"}')
    wrong('file of the Unity package', f'{inside}/GPU-USAGE.txt', None)
    wrong('Unexpected Unity package name: other', f'{inside}/package.json', '{"name": "other"}')
    wrong('.meta of a native plugin', f'{inside}/Runtime/Plugins/macOS/libliberafx_native.dylib.meta', None)
    wrong('.meta without its library', f'{inside}/Runtime/Plugins/macOS/libliberafx_native.dylib', None)
    wrong('native Windows x64 DLL', f'{inside}/Runtime/Plugins/x86_64/liberafx_native.dll', None)
    wrong('Not a Mach-O', f'{inside}/Runtime/Plugins/macOS/libliberafx_native.dylib', LINUX)
    preview = f'{inside}/Editor/Plugins/x86_64/liberafx_live_preview.dll'
    wrong('native Windows x64 DLL', preview, None)
    wrong('has no live preview', preview, windows_library())
    wrong('contains the live preview', f'{inside}/Runtime/Plugins/x86_64/liberafx_native.dll', windows_library() + PREVIEW)
    meta = (unity / f'{preview}.meta').read_text(encoding='utf-8')
    player = '  - first:\n      Standalone: Win64\n    second:\n      enabled: 1\n      settings:\n        CPU: x86_64\n  userData:'
    wrong('editor only, but its .meta names Editor, Win64', f'{preview}.meta', meta.replace('  userData:', player))
    wrong('editor only', f'{preview}.meta', meta.replace('enabled: 0', 'enabled: 1'))
    wrong('names no player', f'{inside}/Runtime/Plugins/x86_64/liberafx_native.dll.meta', meta)
    wrong('must not include the internal Editor/Tests', f'{inside}/Editor/Tests/T.cs', '')
    files.remove_tree(unity / inside / 'Editor/Tests')
    package_checks.check_artifact(unity, 'Unity')

    godot.mkdir()
    packaging.export_sdk(repository, 'Godot', godot / 'Source')
    shutil.copy2(godot / 'Source/VERSION.json', godot)
    write(godot / 'Native', {'win-x64/liberafx.gdextension': GDEXTENSION, 'win-x64/bin/liberafx_godot.dll': windows_library() + GODOT_PREVIEW, 'win-x64/bin/liberafx_godot.release.dll': windows_library(),
                             'linux-x64/bin/libliberafx_godot.so': LINUX + GODOT_PREVIEW, 'linux-x64/bin/libliberafx_godot.release.so': LINUX})
    packaging.stage_copy_ready(repository, 'Godot', godot)
    check({'bin/liberafx_godot.dll', 'bin/libliberafx_godot.so', 'liberafx.gdextension', 'THIRD-PARTY-NOTICES.txt', 'shaders/params/lodfade.gdshaderinc', 'samples/one/one.tscn'}
          < listed(godot / 'liberafx'), 'The Godot folder misses files.')
    package_checks.check_artifact(godot, 'Godot')
    wrong('lacks entry_symbol', 'liberafx/liberafx.gdextension', GDEXTENSION.replace('godot_init', 'other'), godot)
    wrong('lacks the library of macos.release.arm64', 'liberafx/liberafx.gdextension', GDEXTENSION.replace('macos.release', 'macos.x'), godot)
    wrong('for release exports contains the live preview', 'liberafx/bin/liberafx_godot.release.dll', windows_library() + GODOT_PREVIEW, godot)
    wrong('has no live preview', 'liberafx/bin/libliberafx_godot.so', LINUX, godot)
    wrong('libliberafx_godot.release.so', 'liberafx/bin/libliberafx_godot.release.so', None, godot)
    wrong('native Windows x64 DLL', 'liberafx/bin/liberafx_godot.dll', None, godot)
    wrong('Not a 64-bit x86 ELF', 'liberafx/bin/libliberafx_godot.so', MAC, godot)
    wrong('file of the Godot addon', 'liberafx/shaders/params/lodfade.gdshaderinc', None, godot)
    wrong('file of the Godot addon', 'liberafx/shaders/post_process/one.gdshader', None, godot)
    wrong('scene in the samples', 'liberafx/samples/one/one.tscn', None, godot)


def unreal(repository: Path, folder: Path) -> None:
    """What the installer and the automation tool are called with, and what is made of their results."""
    folder.mkdir()
    commands, installs, builds, makes = [], [0], [0], ['Binaries/x.dll', f'{PLUGIN}.uplugin']   # the exit codes, and the files of a build

    def install(installer: Path, project: Path, *options: str) -> subprocess.CompletedProcess:
        check(installer.is_file() and packaging.read_json(project)['FileVersion'] == 3, f'The exported installer is called with {installer} {project}.')
        write(project.parent / 'Plugins' / PLUGIN, {f'{PLUGIN}.uplugin': '{}', 'Source/a.cpp': ''})
        return subprocess.CompletedProcess([], installs[0], '', 'no such project')

    def start(command: list[str], **options) -> subprocess.Popen:
        commands.append(command)
        package = next(Path(item.removeprefix('-Package=')) for item in command if item.startswith('-Package='))
        write(package, {**dict.fromkeys(makes, ''), f'{PLUGIN}.uplugin': '{"FileVersion": 3, "EnabledByDefault": null}'})   # BuildPlugin empties the line
        return subprocess.Popen([sys.executable, '-c', f'raise SystemExit({builds[0]})'], **options)

    def build(name: str, engine: packaging.Engine | None) -> Path:
        return packaging.build_unreal_plugin(repository, folder / name, engine, '5.9', 'Win64', '2026.12.3')

    def descriptor(plugin: Path) -> dict:
        return packaging.read_json(plugin / f'{PLUGIN}.uplugin')
    kept = packaging.install_unreal_plugin, engine_run.start, packaging.EPIC_GAMES
    packaging.install_unreal_plugin, engine_run.start, packaging.EPIC_GAMES = install, start, folder / 'Epic'
    try:
        plugin = build('dry', None)
        version = packaging.read_json(plugin / 'VERSION.json')
        check(plugin == folder / 'dry/UE5.9' / PLUGIN and listed(plugin) == {f'{PLUGIN}.uplugin', 'Source/a.cpp', 'VERSION.json', 'LICENSE'},
              f'The dry run makes {listed(plugin)} in {plugin}.')
        check(version['unrealEngineVersion'] == '5.9' and version['targetPlatforms'] == 'Win64' and version['buildVersion'] == '2026.12.3', f'VERSION.json says {version}.')
        check(not commands, 'A dry run starts a build.')
        check(descriptor(plugin) == {'EnabledByDefault': False}, f'The staged plugin has {descriptor(plugin)}.')
        root = folder / 'UE'
        fails('no Unreal Engine', packaging.Engine.at, root)
        write(root, {'Engine/Build/Build.version': '{"MajorVersion": 5, "MinorVersion": 9}'})
        engine = packaging.Engine.at(root)
        fails('Automation Tool is not at', build, 'built', engine)
        write(root, {'Engine/Build/BatchFiles/RunUAT.bat': '', 'Engine/Build/BatchFiles/RunUAT.sh': ''})
        plugin = build('built', engine)
        check(listed(plugin) == {*makes, 'VERSION.json', 'LICENSE'}, f'The build makes {listed(plugin)}.')
        check(descriptor(plugin) == {'FileVersion': 3, 'EnabledByDefault': False}, f'A project without code would be packaged without the plugin (#522): {descriptor(plugin)}.')
        check(commands[0][:2] == [str(engine.automation_tool), 'BuildPlugin'] and {'-TargetPlatforms=Win64', '-Rocket', f'-Package={plugin}'} <= set(commands[0]),
              f'The tool is called as {commands[0]}.')
        work = folder / 'w'
        work.mkdir()
        zips = packaging.package_unreal_releases(repository, folder / 'zips', '2026.12.3', [engine], 'Win64', work)
        check([file.name for file in zips] == ['LiberaForUnreal-2026.12.3-UE5.9-win64.zip'], f'The zips are {zips}.')
        with zipfile.ZipFile(zips[0]) as archive:
            check(set(archive.namelist()) == {f'{PLUGIN}/{name}' for name in (*makes, 'VERSION.json', 'LICENSE')}, f'The zip has {archive.namelist()}.')
        zips = packaging.package_unreal_releases(repository, folder / 'zips', '2026.12.3', [], 'Linux', work)
        check(zips[0].name == 'LiberaForUnreal-2026.12.3-UE5.10-linux-x64.zip', f'5.10 is newer than 5.9, but the dry run makes {zips[0].name}.')
        fails('absolute output', packaging.package_unreal_releases, repository, Path('zips'), '2026.12.3', [], 'Win64')
        fails('outside the source repository', packaging.package_unreal_releases, repository, repository / 'zips', '2026.12.3', [], 'Win64')
        makes.remove('Binaries/x.dll')
        fails('incomplete', build, 'b2', engine)
        installs[0] = 1
        fails('no such project', build, 'b3', engine)
        installs[0], builds[0] = 0, 6
        fails('BuildPlugin failed: exit 6', build, 'b4', engine)
        check(not list(folder.glob('.lfxue-*')) and not list(work.iterdir()), 'A scratch folder stays.')
        for name in ('5.9', '5.10'):   # the second is a 5.9 in the wrong folder at first
            fails('Unreal Engine', packaging.installed_engines, repository)
            shutil.copytree(root, folder / f'Epic/UE_{name}')
        fails('Unreal Engine 5.10 not found', packaging.installed_engines, repository)
        write(folder / 'Epic/UE_5.10', {'Engine/Build/Build.version': '{"MajorVersion": 5, "MinorVersion": 10}'})
        check([item.version for item in packaging.installed_engines(repository)] == ['5.9', '5.10'], 'The supported engines are not those of compatibility.json.')
    finally:
        packaging.install_unreal_plugin, engine_run.start, packaging.EPIC_GAMES = kept


def zipped(folder: Path) -> None:
    write(folder / 'z', {'b/two.txt': '2', 'one.txt': '1'})
    (folder / 'z/empty').mkdir()
    os.utime(folder / 'z/one.txt', (0, 0))   # before 1980, which a zip cannot say
    packaging.zip_folder(folder / 'z', folder / 'a.zip')
    with zipfile.ZipFile(folder / 'a.zip') as archive:
        check(archive.namelist() == ['one.txt', 'b/two.txt', 'empty/'], f'The zip has {archive.namelist()}.')
    check(not (folder / 'a.zip.part').exists(), 'The unfinished zip stays.')


def notices(folder: Path) -> None:
    spec = importlib.util.spec_from_file_location('notices', Path(__file__).with_name('Copy-DotnetRuntimeNotices.py'))
    command = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(command)
    publish, packages, out = folder / 'publish', folder / 'packages', folder / 'notices'
    publish.mkdir()
    fails('No *.runtimeconfig.json', command.copy_notices, publish, 'win-x64', out, [packages])
    write(publish, {'App.runtimeconfig.json': '{"runtimeOptions": {}}'})
    fails('not a self-contained publish', command.copy_notices, publish, 'win-x64', out, [packages])
    frameworks = [{'name': 'Microsoft.NETCore.App', 'version': '10.0.1'}, {'name': 'Microsoft.AspNetCore.App', 'version': '10.0.2'}, {'name': 'Other', 'version': '1'}]
    write(publish, {'App.runtimeconfig.json': json.dumps({'runtimeOptions': {'includedFrameworks': frameworks}})})
    write(packages, {'microsoft.netcore.app.runtime.win-x64/10.0.1/THIRD-PARTY-NOTICES.TXT': 'net', 'microsoft.netcore.app.runtime.win-x64/10.0.0/THIRD-PARTY-NOTICES.TXT': 'old'})
    fails('Microsoft.AspNetCore.App.Runtime.win-x64 10.0.2 is not in', command.copy_notices, publish, 'win-x64', out, [packages])
    write(folder / 'more', {'Microsoft.AspNetCore.App.Runtime.win-x64/10.0.2/third-party-notices.txt': 'asp'})
    command.copy_notices(publish, 'win-x64', out, [packages, folder / 'more'])
    there = {name: (out / name).read_text() for name in listed(out)}
    check(there == {'dotnet-runtime-THIRD-PARTY-NOTICES.txt': 'net', 'aspnetcore-runtime-THIRD-PARTY-NOTICES.txt': 'asp'}, f'The notices are {there}.')


def assembly(composite: str | None = None, flags=0x6B, signature=0x00525452) -> bytes:
    """The smallest .NET library the check reads; with a name, a component of that composite image."""
    section = bytearray(0x400)
    if composite is not None:
        struct.pack_into('<II', section, 64, 0x1100, 0x40)                          # the CLI header names the ReadyToRun header
        struct.pack_into('<IHHII', section, 0x100, signature, 16, 0, flags, 2)
        struct.pack_into('<IIIIII', section, 0x110, 100, 0x1000, 4, 116, 0x1200, len(composite) + 1)
        section[0x200:0x200 + len(composite)] = composite.encode()
    optional = struct.pack('<H', 0x20B) + bytes(110) + bytes(14 * 8) + struct.pack('<II', 0x1000, 72) + bytes(8)
    header = b'MZ' + bytes(0x3A) + struct.pack('<I', 0x40)
    header += b'PE\0\0' + struct.pack('<HHIIIHH', 0x8664, 1, 0, 0, 0, len(optional), 0x2000) + optional
    header += struct.pack('<8sIIII', b'.text', 0x400, 0x1000, 0x400, 0x400) + bytes(16)
    return header.ljust(0x400, b'\0') + bytes(section)


def published(folder: Path) -> None:
    program = folder / 'Converter'
    contained = json.dumps({'runtimeOptions': {'includedFrameworks': [{'name': 'Microsoft.NETCore.App', 'version': '10.0.1'}]}})
    good = {'App.runtimeconfig.json': contained, 'App.r2r.dll': assembly(), 'App.dll': assembly('App.r2r.dll', 0x6A), 'System.dll': assembly('App.r2r.dll'),
            'native.dll': windows_library(), 'libx.so': LINUX, 'LiberaFx.pdb': '', 'LiberaFxConverter.pdb': '', 'BundledPlugins/Git/Git.dll': assembly()}

    def wrong(what: str, name: str, data: str | bytes | None) -> None:
        shutil.rmtree(program, ignore_errors=True)
        write(program, {key: value for key, value in {**good, name: data}.items() if value is not None})
        fails(what, package_checks.check_published_program, program)
    write(program, good)
    said = package_checks.check_published_program(program)
    check(said == 'Converter: 2 assemblies are compiled into App.r2r.dll.', f'The check of a published program says: {said}')
    package_checks.check_no_shader_compiler(program)
    write(program, {'x/dxcompiler.dll': windows_library()})
    fails('does not ship the shader compiler, but has x/dxcompiler.dll', package_checks.check_no_shader_compiler, program)
    wrong('one *.runtimeconfig.json, not 0', 'App.runtimeconfig.json', None)
    wrong('one *.runtimeconfig.json, not 2', 'Other.runtimeconfig.json', contained)
    wrong('not self-contained', 'App.runtimeconfig.json', '{"runtimeOptions": {}}')
    wrong('has no composite ReadyToRun image App.r2r.dll', 'App.r2r.dll', None)
    for data in (assembly(), assembly('App.r2r.dll', 0x4B), assembly('App.r2r.dll', signature=1), assembly('Other.r2r.dll')):
        wrong('1 of 2 assemblies are not compiled into App.r2r.dll: System.dll', 'System.dll', data)
    wrong('Not a whole Windows or .NET library', 'System.dll', assembly('App.r2r.dll')[:0x420])
    wrong('has debug symbols of others: libSkiaSharp.pdb', 'libSkiaSharp.pdb', '')


def samples(folder: Path) -> None:
    source, editor, name = folder / 'source', folder / 'Editor', 'Samples/NodePack.Studio/'
    fails('has no Samples/NodePack.Studio', package_checks.check_samples, editor, source)
    write(source, {name + 'project.lfxsettings': '{}', name + 'nodes/fx/liberafx-node-pack.json': '{}'})
    write(editor, {name + 'project.lfxsettings': '{}'})
    fails('nodes/fx/liberafx-node-pack.json', package_checks.check_samples, editor, source)
    write(editor, {name + 'nodes/fx/liberafx-node-pack.json': '{}'})
    said = package_checks.check_samples(editor, source)
    check(said == 'Editor: 2 files of Samples/NodePack.Studio.', f'The check of the samples says: {said}')
    write(editor, {name + 'project.lfxsettings': 'x'})
    fails('project.lfxsettings', package_checks.check_samples, editor, source)


def commands(folder: Path) -> None:
    """Each command gets as far as its work with the fewest options, and a failure is one line and exit 1."""
    for command, said in (
            (['Export-EngineSdk.py', '--engine', 'Core', '--output-directory', str(folder)], 'already exists'),
            (['Stage-CopyReadyEngineFolder.py', '--engine', 'Unity', '--artifact-root', str(folder)], 'Missing distribution input'),
            (['Build-UnrealBinaryPlugin.py', '--output-directory', str(folder / 'x')], 'Give --unreal-engine-root'),
            (['Build-UnrealBinaryPlugin.py', '--output-directory', str(folder), '--dry-run'], 'already exists'),
            (['Package-UnrealBinaryReleases.py', '--output-directory', 'x', '--build-version', '2026.12.3', '--dry-run'], 'absolute output'),
            (['Copy-DotnetRuntimeNotices.py', '--publish-directory', str(folder), '--runtime-identifier', 'win-x64', '--destination', str(folder)], 'No *.runtimeconfig.json'),
            (['Check-DesktopPackage.py', str(folder)], 'one *.runtimeconfig.json'),
            (['../Tests/Verify-EngineSdkPackaging.py', '--engine', 'Core', '--artifact-root', str(folder)], 'Missing SDK source manifest')):
        done = subprocess.run([sys.executable, '-B', str(Path(__file__).parent / command[0]), *command[1:]], capture_output=True, text=True, encoding='utf-8', errors='replace')
        check(done.returncode == 1 and done.stderr.startswith('FAIL: ') and said in done.stderr, f"{' '.join(command)} ends with {done.returncode}: {done.stderr}")


def main() -> int:
    with tempfile.TemporaryDirectory(prefix='lfxp-', dir=paths.scratch_root(), ignore_cleanup_errors=True) as name:
        work = Path(name).resolve()
        (work / 'out').mkdir()
        with contextlib.redirect_stdout(io.StringIO()):
            godot_scripts()
            godot_version()
            repository = make_repository(work / 'repository')
            export(repository, work / 'out')
            libraries(work)
            copy_ready(repository, work / 'out')
            unreal(repository, work / 'ue')
            zipped(work)
            notices(work)
            published(work)
            samples(work)
            commands(work)
    for failure in failures:
        print(f'FAIL: {failure}')
    print(f'{len(failures)} problem(s).' if failures else 'OK: exports, copy-ready folders, the prebuilt Unreal plugin, its zips, the .NET notices and the published programs are made and checked as they should be.')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
