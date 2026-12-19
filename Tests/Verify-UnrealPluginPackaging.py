"""Installs the Unreal plugin into throw-away projects and checks what the installer packages, keeps, refuses and links.

  python Tests/Verify-UnrealPluginPackaging.py [--unreal-sdk-root <Export-EngineSdk.py --engine Unreal>] [--scratch-root <folder>]

With --unreal-sdk-root the installer of that export updates the project too, and a plain copy of the plugin is checked."""
import argparse
import hashlib
import json
import re
import shutil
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
NATIVE = f'{WRAPPERS}/LiberaRuntimeCoreNative.cpp'
MODULES = {'LiberaGpuEditor', 'LiberaGpuRuntime', 'LiberaRuntimeCore', 'LiberaRuntimeForUnreal', 'LiberaRuntimeForUnrealEditor'}


def check(condition, message: str) -> None:
    if not condition:
        raise PackagingFailed(message)


def install(installer: Path, project: Path, *options: str) -> None:
    done = packaging.install_unreal_plugin(installer, project, *options)
    check(done.returncode == 0, f"The installer failed for {project} {' '.join(options)}: {(done.stdout + done.stderr).strip()}")


def refuses(reason: str, installer: Path, project: Path, *options: str) -> None:
    done = packaging.install_unreal_plugin(installer, project, *options)
    said = re.sub(r'\x1b\[[0-9;]*m|[\s|]', '', done.stdout + done.stderr)   # PowerShell colors and wraps what it says
    check(done.returncode != 0 and re.sub(r'\s', '', reason) in said, f"The installer {' '.join(options)} should refuse with '{reason}': exit {done.returncode}, {done.stdout}{done.stderr}")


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
    packaged, core = plugin / CORE_IN_PLUGIN / 'Core', sources(paths.REPOSITORY / 'Runtime/Core', '*.cpp')
    check('LbVfxProgram.cpp' in core and sources(packaged, '*.cpp') == core, 'The Core sources in the plugin are not those of the repository.')
    included = Counter()
    for wrapper in (plugin / WRAPPERS).rglob('*.cpp'):
        included.update(name.removeprefix('Core/') for name in re.findall(r'^#include "([^"]+\.cpp)"', wrapper.read_text(encoding='utf-8-sig'), re.MULTILINE))
    # The C ABI (LbInterop*.cpp) is for the native library; the Unreal module calls Core directly.
    wrong = [f'{name} {included[name]} times' for name in core if included[name] != (0 if name.rsplit('/', 1)[-1].startswith('LbInterop') else 1)]
    check(not wrong, f"The plugin must compile each Core file once, and none of the C ABI, but compiles: {', '.join(wrong)}")
    # Every Core file has a wrapper of its own, so the installer has none to add. One here is compiled only in the copied
    # plugin, which no engine test builds: a tools-only file would break every user's build unnoticed.
    generated = sources(plugin / WRAPPERS, 'Generated/*.cpp')
    check(not generated, f"Core files without a wrapper in LiberaRuntimeCore/Private: {[(plugin / WRAPPERS / name).read_text().splitlines()[1] for name in generated]}")
    repository = paths.REPOSITORY / 'Runtime/Integrations/Unreal' / PLUGIN
    missing = [name for name in sources(repository / 'Shaders', '*.us?') if not (plugin / 'Shaders' / name).is_file()]
    check((repository / 'Shaders').is_dir() and not missing, f'Shaders are missing: {missing}')


def exported_sdk(sdk: Path, project: Path, plugin: Path, copied: Path) -> None:
    """An SDK's own installer updates the project; the plugin can then be copied by hand."""
    install(sdk / UNREAL_INSTALLER, project, '-Update')
    shutil.copytree(files.long_path(plugin), files.long_path(copied))
    for name in ('VERSION.json', 'LICENSE'):
        check((copied / name).read_bytes() == (sdk / name).read_bytes(), f'The copied plugin has another {name} than the SDK.')
    check(not (copied / '.libera-core-source-path').exists(), 'The copy-ready plugin contains the mark of a development link.')
    check_hashes(copied)


def updates(installer: Path, root: Path, plugin: Path) -> None:
    """An update replaces and removes only what the installer put there and nobody changed."""
    manifest, notes, owned = plugin / MANIFEST, plugin / 'LocalNotes.txt', plugin / NATIVE
    notes.write_text('Project-local content')
    install(installer, root, '-Update')
    check(notes.read_text() == 'Project-local content', 'An update changed a file that is not its own.')
    kept, original = manifest.read_bytes(), owned.read_bytes()
    changed = original + b'\n// Project-local change\n'

    def with_files(edit) -> None:
        data = json.loads(kept.decode('utf-8-sig'))
        edit(data['Files'])
        manifest.write_text(json.dumps(data), encoding='utf-8')
    owned.write_bytes(changed)
    refuses('Locally modified plugin file preserved', installer, root, '-Update')
    check(owned.read_bytes() == changed, 'An update overwrote a source that the project changed.')
    with_files(lambda entries: entries.remove(next(entry for entry in entries if entry['Path'].replace('\\', '/') == NATIVE)))
    refuses('Unowned plugin file preserved', installer, root, '-Update')
    check(owned.read_bytes() == changed, 'An update overwrote a source that is not its own.')
    owned.write_bytes(original)
    # A wrapper that an older installer generated, when that Core file had no wrapper of its own: it would compile twice.
    digest = hashlib.sha256(b'Core/LbBuiltinNodes.cpp').hexdigest()[:12].upper()
    obsolete = plugin / WRAPPERS / f'Generated/LiberaNative_{digest}.cpp'
    obsolete.parent.mkdir(exist_ok=True)
    obsolete.write_text('#include "HAL/Platform.h"\n#include "Core/LbBuiltinNodes.cpp"\n')
    with_files(lambda entries: entries.append({'Path': str(obsolete.relative_to(plugin)), 'Hash': packaging.sha256(obsolete).upper()}))
    install(installer, root, '-Update')
    check(not obsolete.exists(), 'An unchanged file of an older installation survived the update.')
    check(notes.exists(), 'The cleanup removed a file that is not the installer\'s.')
    check_contents(plugin)
    kept, outside = manifest.read_bytes(), plugin.parent / 'outside.txt'
    outside.write_text('Protected')
    with_files(lambda entries: entries[0].update(Path=str(Path('../outside.txt'))))
    refuses('Path outside plugin rejected', installer, root, '-Update')
    check(outside.read_text() == 'Protected', 'A manifest entry reached a file outside the plugin.')
    manifest.write_bytes(kept)


def make_fixture(root: Path) -> Path:
    """The Runtime folder of a repository that can be changed, with a Core file that has no wrapper; returns its installer."""
    runtime, real = root / 'Fixture/Runtime', paths.REPOSITORY / 'Runtime'
    installer = runtime.parent / UNREAL_INSTALLER
    installer.parent.mkdir(parents=True)
    shutil.copy2(paths.REPOSITORY / UNREAL_INSTALLER, installer)
    for folder in ('Core', 'include'):
        shutil.copytree(real / folder, runtime / folder)
    source = paths.REPOSITORY / UNREAL_INSTALLER
    (installer.parent / PLUGIN).mkdir()
    shutil.copy2(source.parent / PLUGIN / f'{PLUGIN}.uplugin', installer.parent / PLUGIN)
    for folder in ('Source', 'Resources'):
        if (source.parent / PLUGIN / folder).is_dir():
            shutil.copytree(source.parent / PLUGIN / folder, installer.parent / PLUGIN / folder)
    (runtime / 'Core/PackagingFixture.cpp').write_text('int LiberaPackagingFixture = 0;')
    return installer


def added_core_file(installer: Path, project: Path, plugin: Path) -> None:
    install(installer, project, '-Update')
    texts = [file.read_text() for file in (plugin / WRAPPERS / 'Generated').glob('*.cpp')]
    check(len(texts) == 1 and texts[0] == '#include "HAL/Platform.h"\n#include "Core/PackagingFixture.cpp"\n', f'A Core file without a wrapper gets: {texts}')


def links(installer: Path, project: Path, plugin: Path) -> None:
    """A copy becomes a link only when nothing in it is the user's; the copy is kept."""
    live = installer.parent / PLUGIN
    descriptor = project.read_bytes()
    install(installer, project)
    (plugin / NATIVE).write_bytes((live / NATIVE).read_bytes() + b'\n// User edit')
    refuses('Locally modified plugin file preserved', installer, project, '-Link', '-Update')
    shutil.copy2(live / NATIVE, plugin / NATIVE)
    unowned = plugin / 'Source/ProjectLocal.cpp'
    unowned.write_text('// The project\'s own')
    refuses('Unowned plugin source preserved', installer, project, '-Link', '-Update')
    check(unowned.exists(), 'Linking removed a source that is not the installer\'s.')
    unowned.unlink()
    install(installer, project, '-Link', '-Update')
    check(packaging.is_link(plugin), 'The development installation is not a link.')
    install(installer, project, '-Link')
    marker = Path((live / '.libera-core-source-path').read_text(encoding='utf-8-sig').strip())
    check(marker == installer.parents[2], f'The linked plugin takes Core from {marker}.')
    (live / NATIVE).write_bytes((live / NATIVE).read_bytes() + b'\n// Live edit')
    check((plugin / NATIVE).read_bytes().endswith(b'// Live edit'), 'An edit of the sources does not show through the link.')
    check(len(list(project.parent.glob('.libera-plugin-backup-*'))) == 1, 'The copy from before was not kept beside Plugins.')
    refuses('Installing through a link is not supported', installer, project, '-Update')
    check(project.read_bytes() == descriptor, 'Linking changed the project file.')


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
    check(project.read_bytes() == descriptor, 'The installation changed the project file.')
    fixture = make_fixture(root)
    added_core_file(fixture, project, plugin)
    check(not list(plugin.parent.glob('.libera-stage-*')), 'The installer left its staging folder.')
    linked = projects[1].parent / 'Plugins' / PLUGIN
    try:
        links(fixture, projects[1], linked)
    finally:
        if linked.is_junction():
            linked.rmdir()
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
