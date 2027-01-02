"""Checks Tools/Check-Release.py with a small made-up release: it packs, passes, and names each thing that is wrong. No network."""
import contextlib
import importlib.util
import io
import json
import shutil
import sys
import tarfile
import tempfile
import zipfile
from collections.abc import Callable
from pathlib import Path

from liberatools import package_checks, packaging, paths
from liberatools.packaging import PLUGIN


def load(name: str):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), Path(__file__).with_name(f'{name}.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


release, fixtures = load('Check-Release'), load('Test-Packaging')
check, fails, failures, write = fixtures.check, fixtures.fails, fixtures.failures, fixtures.write
VERSION = '2026.12.3'
DESCRIPTOR = json.dumps({'EnabledByDefault': False, 'Modules': [
    {'Name': 'LiberaLivePreview', 'Type': 'Runtime', 'TargetConfigurationDenyList': ['Shipping']},
    *({'Name': name, 'Type': 'Runtime'} for name in ('LiberaRuntimeCore', 'LiberaGpuRuntime', 'LiberaRuntimeForUnreal')), {'Name': 'LiberaTests', 'Type': 'UncookedOnly'}]})


def desktop(file: Path, system: str, revision: str) -> None:
    """A desktop archive as build.yml makes it: the programs can be run, the other files not."""
    root, editor, program, library = release.DESKTOP[system]
    programs = [f'{editor}/LiberaFx{program}', f'Converter/LiberaFxConverter{program}', *(['LiberaFx.exe'] if program else [])]
    texts = dict.fromkeys(['LICENSE', *release.NOTICES, f'{editor}/THIRD-PARTY-NOTICES.txt', f'{editor}/{library}', f'Converter/{library}', *programs], 'x')
    texts['build-info.json'] = json.dumps({'buildVersion': VERSION, 'sourceRevision': revision})
    if root:
        texts['LIBERA FX.app/Contents/Info.plist'] = f'<string>{VERSION}</string>'
    config = json.dumps({'runtimeOptions': {'includedFrameworks': [{'name': 'Microsoft.NETCore.App', 'version': '10.0.1'}]}})
    for folder, name in ((editor, 'LiberaFx'), ('Converter', 'LiberaFxConverter')):
        texts |= {f'{folder}/{name}.runtimeconfig.json': config, f'{folder}/{name}.r2r.dll': fixtures.assembly(), f'{folder}/{name}.dll': fixtures.assembly(f'{name}.r2r.dll')}
    file.parent.mkdir(parents=True, exist_ok=True)
    with (tarfile.open(file, 'w:gz') if system.endswith('gz') else zipfile.ZipFile(file, 'w')) as archive:
        if system.endswith('gz'):
            folder = tarfile.TarInfo(editor)
            folder.type = tarfile.DIRTYPE
            archive.addfile(folder)
        for name, text in texts.items():
            data = text if isinstance(text, bytes) else text.encode()
            mode = 0o755 if name in programs else 0o644
            if system.endswith('gz'):
                item = tarfile.TarInfo(name)
                item.size, item.mode = len(data), mode
                archive.addfile(item, io.BytesIO(data))
            else:
                item = zipfile.ZipInfo(root + name)
                item.external_attr = mode << 16
                archive.writestr(item, data)


def unreal_zip(file: Path, engine: str, revision: str) -> None:
    about = {'engine': 'Unreal', 'sourceRevision': revision, 'uncommittedSource': False, 'buildVersion': VERSION, 'unrealEngineVersion': engine}
    with zipfile.ZipFile(file, 'w') as archive:
        for name, text in {f'{PLUGIN}.uplugin': DESCRIPTOR, 'LICENSE': '', f'Binaries/Win64/UnrealEditor-{PLUGIN}.dll': '', 'Binaries/Win64/UnrealEditor-LiberaRuntimeCore.dll': '',
                           'VERSION.json': json.dumps(about)}.items():
            archive.writestr(f'{PLUGIN}/{name}', text)


def make_downloads(work: Path) -> tuple[Path, list[Path], str]:
    """What the run's artifacts and the Unreal packaging leave, from a small repository; also the commit."""
    repository = fixtures.make_repository(work / 'repository')
    revision, downloads = fixtures.git(repository, 'rev-parse', 'HEAD'), work / 'downloads'
    downloads.mkdir()
    packaging.export_sdk(repository, 'Core', downloads / f'LiberaSDK-source-{VERSION}', VERSION)
    native = {'Unity': {'win-x64/liberafx_native.dll': fixtures.windows_library(), 'win-x64/liberafx_live_preview.dll': fixtures.windows_library() + fixtures.PREVIEW,
                        'linux-x64/libliberafx_live_preview.so': fixtures.LINUX + fixtures.PREVIEW, 'osx-arm64/libliberafx_live_preview.dylib': fixtures.MAC + fixtures.PREVIEW,
                        'linux-x64/libliberafx_native.so': fixtures.LINUX, 'osx-arm64/libliberafx_native.dylib': fixtures.MAC},
              'Godot': {'win-x64/liberafx.gdextension': fixtures.GDEXTENSION, 'win-x64/bin/liberafx_godot.dll': fixtures.windows_library() + fixtures.GODOT_PREVIEW,
                        'win-x64/bin/liberafx_godot.release.dll': fixtures.windows_library(),
                        'linux-x64/bin/libliberafx_godot.so': fixtures.LINUX + fixtures.GODOT_PREVIEW, 'linux-x64/bin/libliberafx_godot.release.so': fixtures.LINUX,
                        'osx-arm64/bin/libliberafx_godot.dylib': fixtures.MAC + fixtures.GODOT_PREVIEW, 'osx-arm64/bin/libliberafx_godot.release.dylib': fixtures.MAC}}
    for engine in ('Unity', 'Godot', 'Unreal'):
        artifact = downloads / f'LiberaFor{engine}-{VERSION}'
        artifact.mkdir()
        packaging.export_sdk(repository, engine, artifact / 'Source', VERSION)
        shutil.copy2(artifact / 'Source/VERSION.json', artifact)
        if engine == 'Unreal':
            write(artifact / PLUGIN, {f'{PLUGIN}.uplugin': '{}', 'LICENSE': '', '.libera-install-manifest.json': '{}', 'VERSION.json': (artifact / 'VERSION.json').read_bytes()})
        else:
            write(artifact / 'Native', native[engine])
            packaging.stage_copy_ready(repository, engine, artifact)
    for system in release.DESKTOP:
        desktop(downloads / f"LiberaFX-{system.split('.')[0]}-{VERSION}" / f'LiberaFX-{VERSION}-{system}', system, revision)
    write(downloads, {f'LiberaFX-windows-x64-{VERSION}/LiberaFX-{VERSION}-windows-x64.msi': 'msi'})
    extra = [work / f'LiberaForUnreal-{VERSION}-UE{engine}-win64.zip' for engine in ('5.8', '5.9')]
    for file in extra:
        unreal_zip(file, file.name.split('-UE')[1][:3], revision)
    return downloads, extra, revision


def repack(file: Path, change: Callable[[dict[str, tuple[int, bytes]]], None]) -> None:
    """Writes an archive again after change edited its members."""
    there = {name: (mode, data) for name, mode, data in release.members(file)}
    change(there)
    with (tarfile.open(file, 'w:gz') if file.name.endswith('gz') else zipfile.ZipFile(file, 'w')) as archive:
        for name, (mode, data) in there.items():
            if file.name.endswith('gz'):
                item = tarfile.TarInfo(name)
                item.size, item.mode = len(data), mode
                archive.addfile(item, io.BytesIO(data))
            else:
                item = zipfile.ZipInfo(name)
                item.external_attr = mode << 16
                archive.writestr(item, data)


def write_sums(assets: Path) -> None:
    (assets / release.SUMS).write_text(''.join(f'{packaging.sha256(file)} *{file.name}\n' for file in sorted(assets.iterdir()) if file.name != release.SUMS), newline='\n')


def checks(work: Path) -> None:
    downloads, extra, revision = make_downloads(work)
    assets, tool = work / 'assets', work / 'Tool.py'
    tool.write_text('# a tool of this release')
    fails('UE5.9-win64.zip', release.pack, VERSION, downloads, assets, extra[:1])
    check(not assets.exists(), 'An incomplete release was started.')
    release.pack(VERSION, downloads, assets, [*extra, tool])
    check({file.name for file in assets.iterdir()} == release.wanted_names(VERSION) | {'Tool.py'}, f'Packed: {sorted(file.name for file in assets.iterdir())}')
    fails('already exists', release.pack, VERSION, downloads, assets, extra)
    with zipfile.ZipFile(assets / f'LiberaForUnity-{VERSION}.zip') as archive:
        check({'VERSION.json', 'Source/sdk-manifest.json', 'works.libera.liberafx/package.json'} < set(archive.namelist()), 'A zip must have the contents of the folder, not the folder.')
    check(b'\r' not in (assets / release.SUMS).read_bytes(), 'sha256sum cannot read carriage returns.')

    def problems(**options) -> list[str]:
        done = release.Check(options.get('version', VERSION), options.get('revision', revision), ['some-user'])
        done.everything(assets)
        return done.problems
    check(not (said := problems()), f'A good release has problems: {said}')

    def wrong(what: str, name: str, change: Callable[[Path], None], sums: bool = True) -> None:
        """After the change, exactly this file has a problem, and this one is said."""
        file = assets / name
        kept = {each: each.read_bytes() for each in (file, assets / release.SUMS) if each.exists()}
        change(file)
        if sums:
            write_sums(assets)
        said = problems()
        check(any(what in problem for problem in said) and all(name in problem for problem in said), f"{name}: expected '{what}', it says {said}")
        file.unlink(missing_ok=True)
        for each, data in kept.items():
            each.write_bytes(data)

    def member(name: str, data: bytes | None = None, mode: int | None = None) -> Callable[[Path], None]:
        """Other bytes or another mode for a member; neither: it is missing."""
        def change(there: dict[str, tuple[int, bytes]]) -> None:
            old = there.pop(name, (0o644, b''))
            if data is not None or mode is not None:
                there[name] = (old[0] if mode is None else mode, old[1] if data is None else data)
        return lambda file: repack(file, change)
    windows, linux, mac = (f'LiberaFX-{VERSION}-{system}' for system in release.DESKTOP)
    unity, godot, core, unreal = (f'{name}-{VERSION}.zip' for name in ('LiberaForUnity', 'LiberaForGodot', 'LiberaSDK-source', 'LiberaForUnreal'))
    binary, app = f'LiberaForUnreal-{VERSION}-UE5.9-win64.zip', 'editor-package/LIBERA FX.app/Contents'
    wrong('differs from its checksum', f'LiberaFX-{VERSION}-windows-x64.msi', lambda file: file.write_text('other'), sums=False)
    wrong('not in the checksum file', 'more.txt', lambda file: file.write_text(''), sums=False)
    wrong('in the checksum file only', 'Tool.py', Path.unlink, sums=False)
    wrong('is missing', mac, Path.unlink)
    wrong('of another version', 'LiberaForUnity-2026.12.2.zip', lambda file: shutil.copy2(assets / unity, file))
    wrong('cannot be read', windows, lambda file: file.write_bytes(b'no zip'))
    wrong('has no LICENSE', windows, member('LICENSE'))
    wrong('has no dotnet-runtime-THIRD', linux, member('dotnet-runtime-THIRD-PARTY-NOTICES.txt'))
    wrong('has no Editor/liberafx_native.dll', windows, member('Editor/liberafx_native.dll'))
    wrong('has no LiberaFx.exe', windows, member('LiberaFx.exe'))
    wrong('LiberaFxConverter cannot be run by everyone (mode 744)', linux, member('Converter/LiberaFxConverter', mode=0o744))
    wrong('LiberaFx cannot be run by everyone', mac, member(f'{app}/MacOS/LiberaFx', mode=0o100644))
    wrong('Info.plist does not have the version', mac, member(f'{app}/Info.plist', b'<string>2026.12.2</string>'))
    wrong('Converter: 1 of 1 assemblies are not compiled into LiberaFxConverter.r2r.dll', linux, member('Converter/LiberaFxConverter.dll', fixtures.assembly()))
    wrong('Contents/MacOS: has no composite ReadyToRun image', mac, member(f'{app}/MacOS/LiberaFx.r2r.dll'))
    wrong('Editor: has debug symbols of others: libSkiaSharp.pdb', windows, member('Editor/libSkiaSharp.pdb', b''))
    wrong('buildVersion is', linux, member('build-info.json', json.dumps({'buildVersion': '2026.12.2', 'sourceRevision': revision}).encode()))
    wrong('is missing or is not JSON', linux, member('build-info.json'))
    wrong("contains 'some-user'", linux, member('Editor/x.pdb', rb'C:\Users\Some-User\src'))
    wrong("contains 'some-user'", windows, member('Editor/x.dll', b'\x01\x02' + 'D:/Some-User/src'.encode('utf-16-le')))
    wrong("contains 'some-user'", unity, member('works.libera.liberafx/USAGE.txt', b'/home/some-user'))
    wrong("contains 'some-user'", 'Tool.py', lambda file: file.write_text('some-user'))
    wrong('bytes of a file differ', core, member('LICENSE', b'other'))
    wrong('bytes of a file differ', unreal, member('Source/LICENSE', b'other'))
    wrong('file of the Unreal plugin', unreal, member(f'{PLUGIN}/.libera-install-manifest.json'))
    wrong('library of every system', unity, lambda file: repack(file, lambda there: [there.pop(name) for name in list(there) if name.startswith('works') and '.so' in name]))
    wrong('library of every system', godot, member('liberafx/bin/libliberafx_godot.dylib'))
    wrong('works.libera.liberafx/VERSION.json: is missing', unity, member('works.libera.liberafx/VERSION.json'))
    wrong('has no Binaries/Win64/UnrealEditor-LiberaRuntimeCore.dll', binary, member(f'{PLUGIN}/Binaries/Win64/UnrealEditor-LiberaRuntimeCore.dll'))
    for text in (b'{}', b'{"EnabledByDefault": true}', b'x', b'{"EnabledByDefault": false}', DESCRIPTOR.replace('Shipping', 'Test').encode(),
                 DESCRIPTOR.replace('UncookedOnly', 'Runtime').encode()):
        wrong('The .uplugin', binary, member(f'{PLUGIN}/{PLUGIN}.uplugin', text))
    large = bytes(package_checks.SAMPLES_LIMIT + 1)
    for name, place in ((unity, 'works.libera.liberafx/Samples~/Large.png'), (godot, 'liberafx/samples/large.png'), (unreal, f'{PLUGIN}/Content/Samples/Large.uasset'),
                        (binary, f'{PLUGIN}/Content/Samples/Large.uasset')):
        wrong(f'the largest is {place}', name, member(place, large))
    for engine, folder in (('Unity', 'Unity'), ('Godot', 'Godot'), ('Unreal', 'Unreal/LiberaRuntimeForUnreal')):   # what the next release would have
        plugin = Path(__file__).resolve().parents[1] / 'Plugins' / folder
        sizes = {f'plugin/{file.relative_to(plugin).as_posix()}': file.stat().st_size for file in (plugin / package_checks.SAMPLES[engine]).rglob('*') if file.is_file()}
        check(bool(sizes), f'There are no samples in the {engine} plugin.')
        package_checks.check_sample_size(sizes, 'plugin', engine)
    wrong("unrealEngineVersion is '5.8'", binary, lambda file: shutil.copy2(assets / binary.replace('5.9', '5.8'), file))
    wrong('has files outside', binary, member('loose.txt', b''))
    for changed in ({'revision': '0' * 40}, {'version': '2026.12.4'}):
        said = ' '.join(problems(**changed))
        for name in (linux, unity, binary) if 'revision' in changed else ('LiberaFX-2026.12.4-linux-x64.tar.gz: is missing',):
            check(name in said, f'{changed}: nothing is said of {name}: {said}')
    write_wrong = assets / release.SUMS
    kept = write_wrong.read_bytes()
    write_wrong.write_bytes(kept.replace(b'\n', b'\r\r\n'))
    fails('cannot read', problems)
    write_wrong.write_bytes(kept)
    drafts(assets, revision)


def drafts(assets: Path, revision: str) -> None:
    def made() -> dict:
        return {'tag_name': f'v{VERSION}', 'draft': True, 'prerelease': True, 'target_commitish': revision,
                'assets': [{'name': file.name, 'state': 'uploaded', 'size': file.stat().st_size, 'digest': f'sha256:{packaging.sha256(file)}'} for file in assets.iterdir()]}
    check(not release.compare_with_draft(made(), assets, revision), f'A good draft has problems: {release.compare_with_draft(made(), assets, revision)}')
    for what, change in {'draft is False': lambda it: it.update(draft=False), 'prerelease is False': lambda it: it.update(prerelease=False), "target_commitish is 'main'": lambda it: it.update(target_commitish='main'),
                         'is not in the draft': lambda it: it['assets'].pop(), 'is only in the draft': lambda it: it['assets'].append({'name': 'more'}), 'size is 1 ': lambda it: it['assets'][0].update(size=1),
                         'digest is None': lambda it: it['assets'][0].update(digest=None), "state is 'starter'": lambda it: it['assets'][0].update(state='starter')}.items():
        changed = made()
        change(changed)
        said = release.compare_with_draft(changed, assets, revision)
        check(len(said) == 1 and what in said[0], f"Expected '{what}' of the draft, it says {said}")
    asked = []

    def run(command: list[str], **options):
        asked.append(command)
        return release.subprocess.CompletedProcess(command, 0, json.dumps([made(), {'tag_name': 'v2026.12.2'}]), '')
    kept, release.subprocess.run = release.subprocess.run, run
    try:
        check(release.draft(VERSION, revision, assets, 'o/r') == [], 'The draft is not found.')
        fails('There are 0 releases', release.draft, '2026.12.9', revision, assets, 'o/r')
    finally:
        release.subprocess.run = kept
    check(all(command[:4] == ['gh', 'api', '--method', 'GET'] for command in asked), f'GitHub is asked with {asked}; the tool must only read.')


def main() -> int:
    with tempfile.TemporaryDirectory(prefix='lfxc-', dir=paths.scratch_root(), ignore_cleanup_errors=True) as name:
        with contextlib.redirect_stdout(io.StringIO()):
            checks(Path(name).resolve())
    for failure in failures:
        print(f'FAIL: {failure}')
    print(f'{len(failures)} problem(s).' if failures else 'OK: a release is packed, checked and compared with its draft, and each fault is named.')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
