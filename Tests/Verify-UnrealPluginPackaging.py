"""Installs the Unreal plugin into throw-away projects and checks what the installer packages, keeps, refuses and links.

  python Tests/Verify-UnrealPluginPackaging.py [--unreal-sdk-root <Export-EngineSdk.py --engine Unreal>] [--scratch-root <folder>]

With --unreal-sdk-root the installer of that export updates the project too, and a plain copy of the plugin is checked."""
import argparse
import ast
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Tools'))
from liberatools import files, packaging, paths, processes
from liberatools.packaging import PLUGIN, UNREAL_INSTALLER, PackagingFailed

MANIFEST = '.libera-install-manifest.json'
CORE_IN_PLUGIN = 'Source/ThirdParty/LiberaRuntimeCore'
WRAPPERS = 'Source/LiberaRuntimeCore/Private'
PREVIEW_WRAPPERS = 'Source/LiberaLivePreview/Private'   # the live preview library: a module that a shipping game does not get
NATIVE = f'{WRAPPERS}/Vm/LiberaRuntimeCoreNative.cpp'
MATERIAL = 'Materials/MF_LiberaColor'
MODULES = {'LiberaEditorTests', 'LiberaGpuEditor', 'LiberaGpuRuntime', 'LiberaLivePreview', 'LiberaRuntimeCore', 'LiberaRuntimeForUnreal', 'LiberaRuntimeForUnrealEditor',
           'LiberaTests', 'LiberaUncooked'}


def check(condition, message: str) -> None:
    if not condition:
        raise PackagingFailed(message)


def install(installer: Path, project: Path, *options: str) -> None:
    done = packaging.install_unreal_plugin(installer, project, *options)
    check(done.returncode == 0, f"The installer failed for {project} {' '.join(options)}: {(done.stdout + done.stderr).strip()}")


def refuses(reason: str, installer: Path, project: Path, *options: str) -> None:
    done = packaging.install_unreal_plugin(installer, project, *options)
    check(done.returncode == 1 and reason in done.stderr and 'Traceback' not in done.stderr, f"The installer {' '.join(options)} should refuse with '{reason}': exit {done.returncode}, {done.stdout}{done.stderr}")


def sources(root: Path, pattern: str) -> list[str]:
    return sorted(file.relative_to(root).as_posix() for file in root.rglob(pattern))


def check_hashes(plugin: Path) -> None:
    for entry in packaging.read_json(plugin / MANIFEST)['Files']:
        file = plugin / entry['Path'].replace('\\', '/')
        check(file.is_file() and packaging.sha256(file).upper() == entry['Hash'].upper(), f"A packaged file is missing or has other bytes: {entry['Path']}")


def check_contents(plugin: Path) -> None:
    """The plugin needs nothing from the repository, and Unreal compiles each Core file once."""
    check_hashes(plugin)
    modules = {name.rsplit('/', 1)[1].removesuffix('.Build.cs') for name in sources(plugin / 'Source', '*.Build.cs')}
    check(modules == MODULES, f'The plugin has the modules {sorted(modules)}.')
    packaged, core = plugin / CORE_IN_PLUGIN / 'Source', sources(paths.REPOSITORY / 'Core/Source', '*.cpp')
    check('Vm/LbVfxProgram.cpp' in core and sources(packaged, '*.cpp') == core, 'The Core sources in the plugin are not those of the repository.')
    included = Counter()
    for wrapper in (*(plugin / WRAPPERS).rglob('*.cpp'), *(plugin / PREVIEW_WRAPPERS).rglob('*.cpp')):
        included.update(name.removeprefix('Source/') for name in re.findall(r'^#include "([^"]+\.cpp)"', wrapper.read_text(encoding='utf-8-sig'), re.MULTILINE))
    # The C ABI (LbInterop*.cpp) is for the native library; the Unreal module calls Core directly.
    wrong = [f'{name} {included[name]} times' for name in core if included[name] != (0 if name.rsplit('/', 1)[-1].startswith('LbInterop') else 1)]
    check(not wrong, f"The plugin must compile each Core file once, and none of the C ABI, but compiles: {', '.join(wrong)}")
    # Every Core file has a wrapper of its own, so the installer has none to add. One here is compiled only in the copied
    # plugin, which no engine test builds: a tools-only file would break every user's build unnoticed.
    generated = sources(plugin / WRAPPERS, 'Generated/*.cpp')
    check(not generated, f"Core files without a wrapper in LiberaRuntimeCore/Private: {[(plugin / WRAPPERS / name).read_text().splitlines()[1] for name in generated]}")
    generated = sources(plugin / PREVIEW_WRAPPERS, 'Generated/*.cpp')
    check(not generated, f"Core files of the live preview without a wrapper in LiberaLivePreview/Private: {generated}")
    strays = [name for name in core if included[name] and name.startswith('Live/Preview/') and
              any(f'{name}"' in wrapper.read_text(encoding='utf-8-sig') for wrapper in (plugin / WRAPPERS).rglob('*.cpp'))]
    check(not strays, f'A shipping game would contain the live preview, as LiberaRuntimeCore compiles {strays}')
    modules = packaging.read_json(plugin / f'{PLUGIN}.uplugin')['Modules']
    in_game = [module['Name'] for module in modules if module['Type'] not in ('Editor', 'UncookedOnly') and module['Name'] != 'LiberaLivePreview']
    leaning = [name for name in in_game if '"LiberaLivePreview"' in (plugin / f'Source/{name}/{name}.Build.cs').read_text(encoding='utf-8-sig')]
    check(in_game and not leaning, f'No module of a game may depend on LiberaLivePreview, which a shipping game does not have: {leaning}')
    repository = paths.REPOSITORY / 'Plugins/Unreal' / PLUGIN
    missing = [name for name in sources(repository / 'Shaders', '*.us?') if not (plugin / 'Shaders' / name).is_file()]
    check((repository / 'Shaders').is_dir() and not missing, f'Shaders are missing: {missing}')
    shipped = sources(repository / 'Content', '*.u*')
    check(f'{MATERIAL}.uasset' in shipped and sources(plugin / 'Content', '*.u*') == shipped, f"The plugin's own assets are missing: {len(sources(plugin / 'Content', '*.u*'))} of {len(shipped)}")


def exported_sdk(sdk: Path, project: Path, plugin: Path, copied: Path) -> None:
    """An SDK's own installer updates the project; the plugin can then be copied by hand."""
    install(sdk / UNREAL_INSTALLER, project, '--update')
    shutil.copytree(files.long_path(plugin), files.long_path(copied))
    for name in ('VERSION.json', 'LICENSE'):
        check((copied / name).read_bytes() == (sdk / name).read_bytes(), f'The copied plugin has another {name} than the SDK.')
    check(not (copied / '.libera-core-source-path').exists(), 'The copy-ready plugin contains the mark of a development link.')
    check_hashes(copied)


def updates(installer: Path, root: Path, plugin: Path) -> None:
    """An update replaces and removes only what the installer put there and nobody changed."""
    manifest, notes, owned = plugin / MANIFEST, plugin / 'LocalNotes.txt', plugin / NATIVE
    notes.write_text('Project-local content')
    install(installer, root, '--update')
    check(notes.read_text() == 'Project-local content', 'An update changed a file that is not its own.')
    kept, original = manifest.read_bytes(), owned.read_bytes()
    changed = original + b'\n// Project-local change\n'

    def with_files(edit) -> None:
        data = json.loads(kept.decode('utf-8-sig'))
        edit(data['Files'])
        manifest.write_text(json.dumps(data), encoding='utf-8')
    owned.write_bytes(changed)
    refuses('Locally modified plugin file preserved', installer, root, '--update')
    check(owned.read_bytes() == changed, 'An update overwrote a source that the project changed.')
    with_files(lambda entries: entries.remove(next(entry for entry in entries if entry['Path'].replace('\\', '/') == NATIVE)))
    refuses('Unowned plugin file preserved', installer, root, '--update')
    check(owned.read_bytes() == changed, 'An update overwrote a source that is not its own.')
    owned.write_bytes(original)
    # A wrapper that an older installer generated, when that Core file had no wrapper of its own: it would compile twice.
    digest = hashlib.sha256(b'Core/LbBuiltinNodes.cpp').hexdigest()[:12].upper()
    obsolete = plugin / WRAPPERS / f'Generated/LiberaNative_{digest}.cpp'
    obsolete.parent.mkdir(exist_ok=True)
    obsolete.write_text('#include "HAL/Platform.h"\n#include "Core/LbBuiltinNodes.cpp"\n')
    with_files(lambda entries: entries.append({'Path': str(obsolete.relative_to(plugin)), 'Hash': packaging.sha256(obsolete).upper()}))
    install(installer, root, '--update')
    check(not obsolete.exists(), 'An unchanged file of an older installation survived the update.')
    check(notes.exists(), 'The cleanup removed a file that is not the installer\'s.')
    # An older installer left the assets out, and the editor made them in the project.
    material = plugin / f'Content/{MATERIAL}.uasset'
    material.write_bytes(b'made by the editor')
    with_files(lambda entries: entries.remove(next(entry for entry in entries if entry['Path'].replace('\\', '/') == f'Content/{MATERIAL}.uasset')))
    install(installer, root, '--update')
    check_contents(plugin)
    kept, outside = manifest.read_bytes(), plugin.parent / 'outside.txt'
    outside.write_text('Protected')
    with_files(lambda entries: entries[0].update(Path=str(Path('../outside.txt'))))
    refuses('Path outside plugin rejected', installer, root, '--update')
    check(outside.read_text() == 'Protected', 'A manifest entry reached a file outside the plugin.')
    manifest.write_bytes(kept)


def make_fixture(root: Path) -> Path:
    """A repository that can be changed, with a Core file that has no wrapper; returns its installer."""
    runtime, real = root / 'Fixture/Core', paths.REPOSITORY / 'Core'
    installer = runtime.parent / UNREAL_INSTALLER
    installer.parent.mkdir(parents=True)
    shutil.copy2(paths.REPOSITORY / UNREAL_INSTALLER, installer)
    (runtime.parent / 'VERSION.json').write_text('{"buildVersion": "fixture"}')
    (installer.parent / 'USAGE.txt').write_text('fixture')
    for folder in ('Source', 'include'):
        shutil.copytree(real / folder, runtime / folder)
    source = paths.REPOSITORY / UNREAL_INSTALLER
    (installer.parent / PLUGIN).mkdir()
    shutil.copy2(source.parent / PLUGIN / f'{PLUGIN}.uplugin', installer.parent / PLUGIN)
    for folder in ('Source', 'Resources'):
        if (source.parent / PLUGIN / folder).is_dir():
            shutil.copytree(source.parent / PLUGIN / folder, installer.parent / PLUGIN / folder)
    (runtime / 'Source/PackagingFixture.cpp').write_text('int LiberaPackagingFixture = 0;')
    return installer


def added_core_file(installer: Path, project: Path, plugin: Path) -> None:
    install(installer, project, '--update')
    check(all('fixture' in (plugin / name).read_text() for name in ('VERSION.json', 'USAGE.txt')), 'The plugin lacks the VERSION.json or USAGE.txt of its SDK.')
    texts = [file.read_text() for file in (plugin / WRAPPERS / 'Generated').glob('*.cpp')]
    check(len(texts) == 1 and texts[0] == '#include "HAL/Platform.h"\n#include "Source/PackagingFixture.cpp"\n', f'A Core file without a wrapper gets: {texts}')


def make_link(link: Path, target: Path) -> None:
    if processes.WINDOWS:
        import _winapi
        _winapi.CreateJunction(str(target), str(link))
    else:
        link.symlink_to(target, target_is_directory=True)


def links(installer: Path, project: Path, plugin: Path) -> None:
    """A copy becomes a link only when nothing in it is the user's; the copy is kept."""
    live = installer.parent / PLUGIN
    descriptor = project.read_bytes()
    install(installer, project)
    (plugin / NATIVE).write_bytes((live / NATIVE).read_bytes() + b'\n// User edit')
    refuses('Locally modified plugin file preserved', installer, project, '--link', '--update')
    shutil.copy2(live / NATIVE, plugin / NATIVE)
    unowned = plugin / 'Source/ProjectLocal.cpp'
    unowned.write_text('// The project\'s own')
    refuses('Unowned plugin source preserved', installer, project, '--link', '--update')
    check(unowned.exists(), 'Linking removed a source that is not the installer\'s.')
    unowned.unlink()
    install(installer, project, '--link', '--update')
    check(packaging.is_link(plugin), 'The development installation is not a link.')
    marker = Path((live / '.libera-core-source-path').read_text(encoding='utf-8-sig').strip())
    check(marker == installer.parents[2] / 'Core', f'The linked plugin takes Core from {marker}.')
    install(installer, project, '--link')
    (live / NATIVE).write_bytes((live / NATIVE).read_bytes() + b'\n// Live edit')
    check((plugin / NATIVE).read_bytes().endswith(b'// Live edit'), 'An edit of the sources does not show through the link.')
    check(len(list(project.parent.glob('.libera-plugin-backup-*'))) == 1, 'The copy from before was not kept beside Plugins.')
    refuses('Installing through a link is not supported', installer, project, '--update')
    elsewhere = project.parent.parent / 'd/Other.uproject'
    (elsewhere.parent / 'Plugins').mkdir(parents=True)
    elsewhere.write_text('{}')
    make_link(elsewhere.parent / 'Plugins' / PLUGIN, project.parent)
    refuses('link points elsewhere', installer, elsewhere, '--link')
    marker = live / '.libera-core-source-path'
    marker.write_text('somewhere')
    refuses('already points elsewhere', installer, project, '--link')
    marker.unlink()
    check(project.read_bytes() == descriptor, 'Linking changed the project file.')


def older_manifest(installer: Path, project: Path, plugin: Path) -> None:
    """An installation of another system or installer: the paths have the other separator."""
    manifest, notes = plugin / MANIFEST, plugin / 'Source/ProjectLocal.cpp'
    kept = packaging.read_json(manifest)
    other = {entry['Path'].replace('\\', '/') if '\\' in entry['Path'] else entry['Path'].replace('/', '\\'): entry['Hash'] for entry in kept['Files']}
    manifest.write_text(json.dumps({**kept, 'Files': [{'Path': path, 'Hash': digest} for path, digest in other.items()]}), encoding='utf-8-sig')
    install(installer, project, '--update')
    check(packaging.read_json(manifest) == kept, 'An update writes another manifest for the same files.')
    check((plugin / NATIVE).is_file() and not notes.exists(), 'An update of an installation with the other separators lost its files.')


def refusals(installer: Path, root: Path, plugin: Path) -> None:
    """What is refused before anything is written."""
    project, manifest = root / 'Packaging.uproject', plugin / MANIFEST
    refuses('The plugin already exists', installer, project)
    refuses('Use --link --update', installer, project, '--link')
    kept = manifest.read_bytes()
    data = json.loads(kept)
    for reason, text in {'Absolute manifest path rejected': {**data, 'Files': [{'Path': 'C:\\x.txt', 'Hash': ''}]}, 'Duplicate installation manifest path': {**data, 'Files': data['Files'] + data['Files'][:1]},
                         'Unsupported installation manifest': {**data, 'Version': 2}, 'The installation manifest cannot be read': None}.items():
        manifest.write_text(json.dumps(text) if text else '{', encoding='utf-8')
        refuses(reason, installer, project, '--update')
    manifest.unlink()
    refuses('no installation manifest', installer, project, '--update')
    manifest.write_bytes(kept)
    others = root.parent / 'others'
    others.mkdir()
    refuses('exactly one .uproject', installer, others)
    refuses('is not a .uproject file', installer, others / 'no.uproject')
    (others / 'x.uproject').write_text('{')
    refuses('The project file cannot be read', installer, others)
    (others / 'y.uproject').write_text('{}')
    refuses('exactly one .uproject', installer, others)
    check(sorted(file.name for file in others.iterdir()) == ['x.uproject', 'y.uproject'], 'A refused installation wrote into the project.')


def pythons(installer: Path, project: Path) -> None:
    """Python 3.11 without any package is enough; an older one is told so before it meets anything it cannot run."""
    text = installer.read_text(encoding='utf-8')
    ast.parse(text, feature_version=(3, 11))
    ast.parse(text, feature_version=(3, 7))   # an older Python must be able to read the file to say it
    options = ['--project-path', str(project), '--update']
    done = subprocess.run([sys.executable, '-I', '-S', '-B', str(installer), *options], stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding='utf-8', errors='replace')
    check(done.returncode == 0, f'The installer needs more than Python alone: {done.stdout}{done.stderr}')
    older = ('import builtins, sys; sys.version_info = (3, 10, 9, "final", 0); sys.version = "3.10.9 (x)"; real = builtins.__import__\n'
             'def only_sys(name, *rest):\n    if name != "sys": raise ImportError(name)\n    return real(name, *rest)\n'
             'code = compile(open(sys.argv[1], encoding="utf-8").read(), sys.argv[1], "exec"); builtins.__import__ = only_sys\nexec(code, {"__name__": "__main__"})')
    done = subprocess.run([sys.executable, '-I', '-c', older, str(installer), *options], stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding='utf-8', errors='replace')
    check(done.returncode == 1 and done.stderr.startswith('Python 3.11 or later is needed; this is 3.10.9'), f'An older Python ends with {done.returncode}: {done.stdout}{done.stderr}')


def verify(root: Path, sdk: Path | None) -> None:
    installer = paths.REPOSITORY / UNREAL_INSTALLER
    projects = [root / 'a/Packaging.uproject', root / 'b/Linked.uproject']
    for project in projects:
        project.parent.mkdir()
        project.write_text('{"FileVersion":3,"EngineAssociation":"5.9","Modules":[]}')
    project, plugin = projects[0], projects[0].parent / 'Plugins' / PLUGIN
    descriptor = project.read_bytes()
    install(installer, project)
    check_contents(plugin)
    if sdk:
        exported_sdk(sdk, project, plugin, root / 'c' / PLUGIN)
    updates(installer, project.parent, plugin)
    older_manifest(installer, project, plugin)
    refusals(installer, project.parent, plugin)
    pythons(installer, project)
    deep = root / '/'.join(['a-folder-with-a-long-name'] * 6) / 'Deep.uproject'   # over 260 characters with the plugin's own paths
    deep.parent.mkdir(parents=True)
    deep.write_text('{}')
    install(installer, deep)
    check_hashes(Path(files.long_path(deep.parent / 'Plugins' / PLUGIN)))
    check(project.read_bytes() == descriptor, 'The installation changed the project file.')
    fixture = make_fixture(root)
    added_core_file(fixture, project, plugin)
    check(not list(plugin.parent.glob('.libera-stage-*')), 'The installer left its staging folder.')
    linked = projects[1].parent / 'Plugins' / PLUGIN
    try:
        links(fixture, projects[1], linked)
    finally:
        for link in (linked, root / 'd/Plugins' / PLUGIN):
            if link.is_junction():
                link.rmdir()
    print('The Unreal plugin packages its sources, keeps what is not its own, and links: all checks passed.')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--unreal-sdk-root', type=files.full_path)
    parser.add_argument('--scratch-root', type=files.full_path, default=files.full_path(tempfile.gettempdir()), help='where the projects go (default: %(default)s)')
    options = parser.parse_args()

    def work() -> None:
        with packaging.scratch(options.scratch_root, 'lfxue-') as root:
            verify(root, options.unreal_sdk_root)
    with processes.children_end_with_me():
        return packaging.run_command(work)


if __name__ == '__main__':
    sys.exit(main())
