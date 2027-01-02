"""Packs the files of a release, checks them, and compares them with the draft on GitHub. It never creates, changes or publishes a
release: from GitHub it only reads.

  python Tools/Check-Release.py pack --version 2026.12.1 --downloads <folder> --assets <new folder> --add <Unreal zips> ...
  python Tools/Check-Release.py check --version 2026.12.1 --revision <full commit> --assets <folder>
  python Tools/Check-Release.py draft --version 2026.12.1 --revision <full commit> --assets <folder>

pack: --downloads is what `gh run download` made of the build.yml run, one folder for each artifact. The SDK folders become zips of
their contents, the desktop archives are copied, and SHA256SUMS.txt is written.
check: checksums, manifests, native libraries, entry points and their Unix modes, notices, licences, versions, that the
desktop programs are compiled ahead of time, and that no path or user name of this machine is in any file (--refuse adds words
to look for).
draft: the draft has exactly these files, with the same sizes and digests, and is a prerelease of that commit.

All problems are listed, not only the first; any makes the exit code 1."""
import argparse
import getpass
import json
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from collections.abc import Iterator
from pathlib import Path

from liberatools import files, package_checks, packaging, paths
from liberatools.packaging import PLUGIN, PackagingFailed

SUMS = 'SHA256SUMS.txt'
NOTICES = ('THIRD-PARTY-NOTICES.txt', 'dotnet-runtime-THIRD-PARTY-NOTICES.txt', 'aspnetcore-runtime-THIRD-PARTY-NOTICES.txt')
SDK = {'LiberaSDK-source': 'Core', 'LiberaForUnity': 'Unity', 'LiberaForGodot': 'Godot', 'LiberaForUnreal': 'Unreal'}
# The folder that holds everything, the editor's folder and the suffixes of programs and of the native library.
DESKTOP = {'windows-x64.zip': ('', 'Editor', '.exe', 'liberafx_native.dll'), 'linux-x64.tar.gz': ('', 'Editor', '', 'libliberafx_native.so'),
           'macos-arm64.zip': ('editor-package/', 'LIBERA FX.app/Contents/MacOS', '', 'libliberafx_native.dylib')}


def sdk_zip(name: str, version: str) -> str:
    return f'{name}-{version}.zip'


def desktop_names(version: str) -> list[str]:
    return [f'LiberaFX-{version}-{system}' for system in (*DESKTOP, 'windows-x64.msi')]


def wanted_names(version: str) -> set[str]:
    """Every file a release must have; more may be there."""
    unreal = packaging.read_json(paths.REPOSITORY / 'SDK/compatibility.json')['unreal']['supportedVersions']
    return {SUMS, *desktop_names(version), *(sdk_zip(name, version) for name in SDK), *(f'LiberaForUnreal-{version}-UE{engine}-win64.zip' for engine in unreal)}


# --- pack --------------------------------------------------------------------------------------------------------------------
def pack(version: str, downloads: Path, assets: Path, more: list[Path]) -> None:
    if assets.exists():
        raise PackagingFailed(f'The folder already exists; choose a new one: {assets}')
    folders = {sdk_zip(name, version): downloads / f'{name}-{version}' for name in SDK}
    found = {file.name: file for file in (*downloads.glob(f'LiberaFX-*-{version}/*'), *more)}
    missing = [str(place) for place in (*folders.values(), *more) if not place.exists()]
    missing += sorted(wanted_names(version) - {SUMS, *folders, *found})
    if missing:
        raise PackagingFailed(f"Missing for the release: {', '.join(missing)}")
    assets.mkdir(parents=True)
    for name, folder in folders.items():
        packaging.zip_folder(folder, assets / name)
    for name, file in found.items():
        shutil.copy2(file, assets / name)
    packed = sorted(file for file in assets.iterdir())
    (assets / SUMS).write_text(''.join(f'{packaging.sha256(file)} *{file.name}\n' for file in packed), encoding='utf-8', newline='\n')
    print(f'Packed {len(packed)} files and {SUMS}: {assets}')


def read_sums(assets: Path) -> dict[str, str]:
    """The name of each file and its hash."""
    lines = package_checks.need_file(assets / SUMS, 'checksum file').read_text(encoding='utf-8').splitlines()
    if wrong := [line for line in lines if not re.fullmatch(r'[0-9a-f]{64} \*[^/\\]+', line)]:
        raise PackagingFailed(f'{SUMS} has a line that sha256sum cannot read: {wrong[0]!r}')
    return {line[66:]: line[:64] for line in lines}


# --- check -------------------------------------------------------------------------------------------------------------------
def members(file: Path) -> Iterator[tuple[str, int, bytes]]:
    """Name, Unix mode and bytes of every file in an archive; a file that is no archive is its own only member."""
    if file.suffix == '.zip':
        with zipfile.ZipFile(file) as archive:
            for item in archive.infolist():
                if not item.is_dir():
                    yield item.filename, item.external_attr >> 16, archive.read(item)   # this also checks the CRC
    elif file.name.endswith('.tar.gz'):
        with tarfile.open(file) as archive:
            for item in archive:
                if item.isfile():
                    yield item.name, item.mode, archive.extractfile(item).read()
    else:
        yield file.name, 0, file.read_bytes()


def words_of_this_machine() -> list[str]:
    """What tells where something was built: the user, and the test workspace."""
    return [word for word in (getpass.getuser(), Path.home().name, paths.WORKSPACE.name) if len(word) > 3]


class Check:
    def __init__(self, version: str, revision: str, refuse: list[str]):
        self.version, self.revision, self.problems = version, revision, []
        words = {word.lower() for word in refuse}
        self.refused = {encoded: word for word in words for encoded in (word.encode(), word.encode('utf-16-le'))}

    def need(self, condition, problem: str) -> None:
        if not condition:
            self.problems.append(problem)

    def private(self, where: str, data: bytes) -> None:
        lowered = data.lower()
        for encoded, word in self.refused.items():
            if (at := lowered.find(encoded)) >= 0:
                around = data[max(0, at - 60):at + 60].replace(b'\0', b'').decode('ascii', errors='replace')
                self.problems.append(f"{where}: contains '{word}': ...{re.sub(r'[^ -~]', '.', around)}...")
                return

    def version_file(self, where: str, text: bytes | None, **more) -> None:
        wanted = {'sourceRevision': self.revision, 'buildVersion': self.version, **more}
        try:
            data = json.loads(text.decode('utf-8-sig'))
        except (AttributeError, ValueError):
            self.problems.append(f'{where}: is missing or is not JSON')
            return
        for key, value in wanted.items():
            self.need(data.get(key) == value, f'{where}: {key} is {data.get(key)!r}, not {value!r}')

    def sdk(self, file: Path, engine: str, scratch: Path) -> None:
        with zipfile.ZipFile(file) as archive:
            archive.extractall(files.long_path(scratch))
            sizes = {item.filename: item.file_size for item in archive.infolist()}
        for path in Path(files.long_path(scratch)).rglob('*'):
            if path.is_file():
                self.private(f'{file.name}: {path.name}', path.read_bytes())
        try:
            if engine == 'Unreal':
                package_checks.check_manifest(Path(files.long_path(scratch / 'Source')), engine)
                for name in (f'{PLUGIN}.uplugin', 'LICENSE', '.libera-install-manifest.json'):
                    package_checks.need_file(scratch / PLUGIN / name, 'file of the Unreal plugin')
            else:
                package_checks.check_artifact(scratch, engine)
            if engine in package_checks.SAMPLES:
                package_checks.check_sample_size(sizes, packaging.COPY_READY[engine].folder if engine in packaging.COPY_READY else PLUGIN, engine)
        except PackagingFailed as error:
            self.problems.append(f'{file.name}: {error}')
        ready = packaging.COPY_READY.get(engine)
        for place in ('VERSION.json', 'sdk-manifest.json' if engine == 'Core' else f'{ready.folder if ready else PLUGIN}/VERSION.json'):
            there = scratch / place
            self.version_file(f'{file.name}: {place}', there.read_bytes() if there.is_file() else None, engine=engine, uncommittedSource=False)
        for library in {**ready.required, **ready.optional}.values() if ready else ():
            self.need((scratch / ready.folder / library).is_file(), f'{file.name}: a release needs the library of every system: {library}')

    def unreal_binary(self, file: Path, engine: str) -> None:
        there = {name: data for name, _, data in self.read(file)}
        self.version_file(f'{file.name}: VERSION.json', there.get(f'{PLUGIN}/VERSION.json'), engine='Unreal', uncommittedSource=False, unrealEngineVersion=engine)
        for name in (f'{PLUGIN}.uplugin', 'LICENSE', f'Binaries/Win64/UnrealEditor-{PLUGIN}.dll', 'Binaries/Win64/UnrealEditor-LiberaRuntimeCore.dll'):
            self.need(f'{PLUGIN}/{name}' in there, f'{file.name}: has no {name}')
        try:
            package_checks.check_unreal_descriptor(there.get(f'{PLUGIN}/{PLUGIN}.uplugin', b''))
            package_checks.check_sample_size({name: len(data) for name, data in there.items()}, PLUGIN, 'Unreal')
        except PackagingFailed as error:
            self.problems.append(f'{file.name}: {error}')
        self.need(all(name.startswith(f'{PLUGIN}/') for name in there), f'{file.name}: has files outside {PLUGIN}')

    def read(self, file: Path) -> Iterator[tuple[str, int, bytes]]:
        for name, mode, data in members(file):
            self.private(f'{file.name}: {name}', data)
            yield name, mode, data

    def desktop(self, file: Path, system: str) -> None:
        root, editor, program, library = DESKTOP[system]
        small = {f'{root}build-info.json', f'{root}LIBERA FX.app/Contents/Info.plist'}
        modes, texts = {}, {}
        published = [package_checks.PublishedProgram(folder) for folder in (editor, 'Converter')]
        for name, mode, data in self.read(file):
            name = name.removeprefix('./')
            modes[name] = mode
            if name in small:
                texts[name] = data
            for part in published:
                if name.startswith(f'{root}{part.name}/'):
                    part.add(name.removeprefix(f'{root}{part.name}/'), data)
        for part in published:
            try:
                part.check()
            except PackagingFailed as error:
                self.problems.append(f'{file.name}: {error}')
        programs = [f'{editor}/LiberaFx{program}', f'Converter/LiberaFxConverter{program}', *(['LiberaFx.exe'] if program else [])]
        for name in ('LICENSE', *NOTICES, f'{editor}/THIRD-PARTY-NOTICES.txt', *programs, f'{editor}/{library}', f'Converter/{library}'):
            self.need(root + name in modes, f'{file.name}: has no {name}')
        if not program:
            for name in programs:
                self.need(modes.get(root + name, 0o111) & 0o111 == 0o111, f'{file.name}: {name} cannot be run by everyone (mode {modes.get(root + name, 0) & 0o777:o})')
        self.version_file(f'{file.name}: build-info.json', texts.get(f'{root}build-info.json'))
        if root:
            self.need(self.version.encode() in texts.get(f'{root}LIBERA FX.app/Contents/Info.plist', b''), f'{file.name}: Info.plist does not have the version')

    def everything(self, assets: Path) -> None:
        sums, there = read_sums(assets), {file.name: file for file in assets.iterdir()}
        for name in sorted(wanted_names(self.version) - there.keys()):
            self.problems.append(f'{name}: is missing')
        for name in sorted(sums.keys() ^ (there.keys() - {SUMS})):
            self.problems.append(f'{name}: is ' + ('in the checksum file only' if name in sums else 'not in the checksum file'))
        for name, file in sorted(there.items()):
            print(f'Checking {name}')
            if name in sums:
                self.need(packaging.sha256(file) == sums[name], f'{name}: differs from its checksum')
            try:
                self.one(name, file)
            except (zipfile.BadZipFile, tarfile.TarError, EOFError, OSError) as error:
                self.problems.append(f'{name}: cannot be read: {error}')

    def one(self, name: str, file: Path) -> None:
        for sdk, engine in SDK.items():
            if name == sdk_zip(sdk, self.version):
                with packaging.scratch(Path(tempfile.gettempdir()), 'lfxr-') as scratch:
                    self.sdk(file, engine, scratch)
                return
        if unreal := re.fullmatch(rf'LiberaForUnreal-{re.escape(self.version)}-UE([0-9.]+)-win64\.zip', name):
            self.unreal_binary(file, unreal[1])
        elif (system := name.removeprefix(f'LiberaFX-{self.version}-')) in DESKTOP:
            self.desktop(file, system)
        else:
            self.need(self.version in name or not name.startswith('Libera'), f'{name}: is of another version')
            for _ in self.read(file):
                pass


# --- draft -------------------------------------------------------------------------------------------------------------------
def read_releases(repository: str) -> list[dict]:
    done = subprocess.run(['gh', 'api', '--method', 'GET', f'repos/{repository}/releases?per_page=20'], capture_output=True, text=True, encoding='utf-8')
    if done.returncode:
        raise PackagingFailed(f'GitHub does not list the releases: {done.stderr.strip()}')
    return json.loads(done.stdout)


def compare_with_draft(release: dict, assets: Path, revision: str) -> list[str]:
    problems = [f'The release: {key} is {release[key]!r}, not {value!r}' for key, value in {'draft': True, 'prerelease': True, 'target_commitish': revision}.items()
                if release[key] != value]
    here, there = {file.name: file for file in assets.iterdir()}, {asset['name']: asset for asset in release['assets']}
    problems += [f'{name}: is not in the draft' for name in sorted(here.keys() - there.keys())] + [f'{name}: is only in the draft' for name in sorted(there.keys() - here.keys())]
    for name in sorted(here.keys() & there.keys()):
        asset, file = there[name], here[name]
        for key, value in {'state': 'uploaded', 'size': file.stat().st_size, 'digest': f'sha256:{packaging.sha256(file)}'}.items():
            if asset.get(key) != value:
                problems.append(f'{name}: {key} is {asset.get(key)!r} in the draft, not {value!r}')
    return problems


def draft(version: str, revision: str, assets: Path, repository: str) -> list[str]:
    found = [release for release in read_releases(repository) if release['tag_name'] == f'v{version}']
    if len(found) != 1:
        raise PackagingFailed(f'There are {len(found)} releases v{version} among the latest of {repository}.')
    return compare_with_draft(found[0], assets, revision)


# --- The command ---------------------------------------------------------------------------------------------------------------
def revision(text: str) -> str:
    if not re.fullmatch(r'[0-9a-f]{40}', text):
        raise ValueError
    return text


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    kinds = parser.add_subparsers(dest='kind', required=True)
    for kind in ('pack', 'check', 'draft'):
        command = kinds.add_parser(kind)
        command.add_argument('--version', type=packaging.build_version, required=True, help='year.month.build')
        command.add_argument('--assets', type=files.full_path, required=True, help='the folder with the files of the release')
        if kind != 'pack':
            command.add_argument('--revision', type=revision, required=True, help='the full commit the run was built from')
    kinds.choices['pack'].add_argument('--downloads', type=files.full_path, required=True)
    kinds.choices['pack'].add_argument('--add', type=files.full_path, nargs='+', default=[], help='more files: the prebuilt Unreal zips and what else the release has')
    kinds.choices['check'].add_argument('--refuse', nargs='+', default=[], help='more words that must be in no file, such as the name of a project')
    kinds.choices['draft'].add_argument('--repository', default='Libera-Works/LiberaFX')
    options = parser.parse_args()

    def work() -> None:
        if options.kind == 'pack':
            pack(options.version, options.downloads, options.assets, options.add)
            return
        if options.kind == 'draft':
            problems = draft(options.version, options.revision, options.assets, options.repository)
        else:
            check = Check(options.version, options.revision, [*words_of_this_machine(), *options.refuse])
            check.everything(options.assets)
            problems = check.problems
        for problem in problems[:100]:
            print(problem)
        if problems:
            raise PackagingFailed(f'{len(problems)} problem(s).')
        print(f"OK: {'the draft is the same as' if options.kind == 'draft' else 'nothing is wrong with'} the {len(list(options.assets.iterdir()))} files of {options.version}.")
    return packaging.run_command(work)


if __name__ == '__main__':
    sys.exit(main())
