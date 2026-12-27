"""Installs the LIBERA FX plugin into an Unreal project: copies it with the native Core sources, or links it for development.

  python Install-LiberaRuntimeForUnreal.py --project-path "C:/YourProject/YourProject.uproject" [--update] [--link]

It needs Python 3.11 or later (some systems call it python3) and no packages. The plugin folder of a release needs neither: copy it.
It writes nothing outside <project>/Plugins (--link also keeps the copy it replaces, beside Plugins), never replaces a file that
you changed or that is not its own, and neither builds nor starts Unreal."""
import sys

if sys.version_info < (3, 11):   # before anything an older Python cannot run
    sys.exit('Python 3.11 or later is needed; this is %s (%s). Get it from https://www.python.org/downloads/ or your system.' % (sys.version.split()[0], sys.executable))

import argparse
import hashlib
import json
import os
import re
import shutil
import uuid
from pathlib import Path, PureWindowsPath

PLUGIN = 'LiberaRuntimeForUnreal'
MANIFEST = '.libera-install-manifest.json'
CORE_MARKER = '.libera-core-source-path'
WINDOWS = sys.platform == 'win32'


class Refused(Exception):
    """What the user is told. Nothing of theirs was replaced."""


# --- Files -------------------------------------------------------------------------------------------------------------------
def long(path: Path) -> Path:
    """Windows refuses paths over 260 characters unless they are written this way."""
    text = os.path.abspath(path)
    if not WINDOWS or text.startswith('\\\\?\\'):
        return Path(text)
    return Path('\\\\?\\UNC' + text[1:] if text.startswith('\\\\') else '\\\\?\\' + text)


def plain(path: Path) -> str:
    """As the user writes it."""
    return re.sub(r'^\\\\\?\\(UNC(?=\\))?', lambda prefix: '\\' if prefix[1] else '', str(path))


def is_link(path: Path) -> bool:
    """A symbolic link or a junction."""
    try:
        return path.is_symlink() or WINDOWS and os.lstat(path).st_reparse_tag == 0xA0000003
    except FileNotFoundError:
        return False


def refuse_links(path: Path, limit: Path) -> None:
    """Nothing is read or written through a link between limit and path, both included."""
    for place in (path, *path.parents):
        if is_link(place):
            raise Refused(f'Installing through a link is not supported: {plain(place)}')
        if place == limit:
            return


def file_hash(path: Path) -> str:
    with open(path, 'rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest().upper()


def key(relative: str) -> str:
    """The same for every spelling of one file: manifests from Windows have backslashes."""
    return os.path.normcase(relative.replace('\\', '/'))


def inside(root: Path, relative: str) -> Path:
    """A path of the manifest below root."""
    spelled = relative.replace('\\', '/')
    if PureWindowsPath(spelled).anchor:
        raise Refused(f'Absolute manifest path rejected: {relative}')
    if os.path.normpath(spelled).split(os.sep)[0] in ('..', '.'):
        raise Refused(f'Path outside plugin rejected: {relative}')
    return root / os.path.normpath(spelled)


def files_below(root: Path) -> list[Path]:
    found = []
    for folder, folders, names in os.walk(root):
        for name in (*folders, *names):
            if is_link(Path(folder, name)):
                raise Refused(f'Installing through a link is not supported: {plain(Path(folder, name))}')
        found += [Path(folder, name) for name in names]
    return sorted(found)


def copy(source: Path, target: Path) -> None:
    """With the file's time, but not read-only: a later update must be able to replace it."""
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    times = source.stat()
    os.utime(target, ns=(times.st_atime_ns, times.st_mtime_ns))


# --- The project and what is installed ------------------------------------------------------------------------------------------
class Installation:
    def __init__(self, given: Path):
        here = long(Path(__file__).parent)
        self.source, self.core, self.usage = here / PLUGIN, here.parents[1] / 'Core', here / 'USAGE.txt'
        self.project = self.find_project(long(given))
        self.plugins = self.project.parent / 'Plugins'
        self.target = self.plugins / PLUGIN

    @staticmethod
    def find_project(given: Path) -> Path:
        if given.is_dir():
            found = sorted(given.glob('*.uproject'))
            if len(found) != 1:
                raise Refused('Give a folder with exactly one .uproject file, or the file itself.')
            given = found[0]
        if not given.is_file() or given.suffix != '.uproject':
            raise Refused(f'This is not a .uproject file: {plain(given)}')
        try:
            json.loads(given.read_text(encoding='utf-8-sig'))
        except ValueError as error:
            raise Refused(f'The project file cannot be read: {plain(given)}: {error}') from None
        return given

    def recorded(self) -> dict[str, tuple[str, str]]:
        """What an earlier installation put there: the path as it wrote it, and the hash."""
        file = self.target / MANIFEST
        if not file.is_file():
            raise Refused('The existing plugin has no installation manifest; it is not replaced.')
        refuse_links(file, self.project.parent)
        try:
            manifest = json.loads(file.read_text(encoding='utf-8-sig'))
        except ValueError:
            raise Refused('The installation manifest cannot be read; the plugin is not replaced.') from None
        if not isinstance(manifest, dict) or manifest.get('Version') != 1 or manifest.get('Plugin') != PLUGIN:
            raise Refused('Unsupported installation manifest.')
        found = {}
        for entry in manifest['Files']:
            refuse_links(inside(self.target, entry['Path']), self.project.parent)
            if key(entry['Path']) in found:
                raise Refused('Duplicate installation manifest path.')
            found[key(entry['Path'])] = entry['Path'], entry['Hash']
        return found

    # --- Copy ----------------------------------------------------------------------------------------------------------------
    def install(self, update: bool) -> None:
        refuse_links(self.target, self.project.parent)
        previous = {}
        if self.target.exists():
            if not update:
                raise Refused('The plugin already exists. Use --update to update what the installer put there and nobody changed.')
            previous = self.recorded()
        self.plugins.mkdir(exist_ok=True)
        stage = self.plugins / f'.libera-stage-{uuid.uuid4().hex}'
        stage.mkdir()
        try:
            self.fill(stage)
            incoming = {key(str(file.relative_to(stage))): (str(file.relative_to(stage)), file_hash(file)) for file in files_below(stage)}
            self.adopt_generated(previous, incoming)
            self.check(previous, incoming)
            # The paths have this system's separators, as older installers wrote them and compare them.
            entries = [{'Path': path, 'Hash': digest} for path, digest in incoming.values()]
            (stage / MANIFEST).write_text(json.dumps({'Version': 1, 'Plugin': PLUGIN, 'Files': entries}, indent=2, ensure_ascii=False), encoding='utf-8')
            if self.target.exists():
                self.bring_up_to_date(stage, previous, incoming)
            else:
                stage.rename(self.target)
        finally:
            if stage.exists():
                shutil.rmtree(stage)
        print(f'Installed source plugin: {plain(self.target)}')
        print('No Unreal build was run. Existing project/configuration files were not changed.')

    def fill(self, stage: Path) -> None:
        """The whole plugin: its own files, the Core sources, and a wrapper for each Core source that has none."""
        copy(self.source / f'{PLUGIN}.uplugin', stage / f'{PLUGIN}.uplugin')
        for file in (self.usage, self.core.parent / 'VERSION.json', self.core.parent / 'LICENSE'):
            if file.is_file():
                refuse_links(file, file.parent)
                copy(file, stage / file.name)
        bundle = stage / 'Source/ThirdParty/LiberaRuntimeCore'
        for start, folders, end in ((self.source, ('Source', 'Resources', 'Shaders', 'Content'), stage), (self.core, ('Source', 'include'), bundle)):
            for folder in folders:
                if (start / folder).is_dir():
                    refuse_links(start / folder, start)
                    for file in files_below(start / folder):
                        copy(file, end / file.relative_to(start))
        # The live preview library is in a module of its own, which a shipping game does not get.
        core, preview, wrapped = stage / 'Source/LiberaRuntimeCore/Private', stage / 'Source/LiberaLivePreview/Private', set()
        for wrapper in (*core.rglob('*.cpp'), *preview.rglob('*.cpp')):
            for source in re.findall(r'^#include\s+"([^"\r\n]+\.cpp)"', wrapper.read_text(encoding='utf-8-sig'), re.MULTILINE):
                wrapped.add('Source/' + source.replace('\\', '/').removeprefix('Source/'))
        for file in sorted((bundle / 'Source').rglob('*.cpp')):
            source = file.relative_to(bundle).as_posix()
            # The C ABI (LbInterop*.cpp) is for the native library: the Unreal module calls Core directly.
            if source in wrapped or file.name.startswith('LbInterop'):
                continue
            wrapper = (preview if source.startswith('Source/Live/Preview/') else core) / f"Generated/LiberaNative_{hashlib.sha256(source.encode()).hexdigest()[:12].upper()}.cpp"
            wrapper.parent.mkdir(exist_ok=True)
            wrapper.write_text(f'#include "HAL/Platform.h"\n#include "{source}"\n', encoding='utf-8', newline='\n')

    def adopt_generated(self, previous: dict[str, tuple[str, str]], incoming: dict[str, tuple[str, str]]) -> None:
        """The editor makes a missing asset of the plugin itself. An older installer left them out, so such files are no project's own."""
        for name, (path, _) in incoming.items():
            there = self.target / path
            if name not in previous and Path(path).parts[0] == 'Content' and there.is_file():
                refuse_links(there, self.project.parent)
                previous[name] = path, file_hash(there)

    def check(self, previous: dict[str, tuple[str, str]], incoming: dict[str, tuple[str, str]]) -> None:
        """Before anything is replaced: what is there is what an earlier installation wrote, or already what comes."""
        for name, (path, digest) in previous.items():
            there = inside(self.target, path)
            if there.exists() and file_hash(there) not in (digest, incoming.get(name, ('', ''))[1]):
                raise Refused(f'Locally modified plugin file preserved; update stopped: {path}')
        for name, (path, digest) in incoming.items():
            there = self.target / path
            refuse_links(there, self.project.parent)
            if name not in previous and there.exists() and file_hash(there) != digest:
                raise Refused(f'Unowned plugin file preserved; update stopped: {path}')

    def bring_up_to_date(self, stage: Path, previous: dict[str, tuple[str, str]], incoming: dict[str, tuple[str, str]]) -> None:
        for name, (path, digest) in incoming.items():
            there = self.target / path
            if there.exists() and file_hash(there) not in (digest, previous.get(name, ('', ''))[1]):
                raise Refused(f'Plugin changed during installation; file preserved: {path}')
            there.parent.mkdir(parents=True, exist_ok=True)
            os.replace(stage / path, there)
        for name, (path, digest) in previous.items():
            there = inside(self.target, path)
            if name not in incoming and there.exists():
                if file_hash(there) != digest:
                    raise Refused(f'Changed obsolete file preserved: {path}')
                there.unlink()
        os.replace(stage / MANIFEST, self.target / MANIFEST)

    # --- Link ----------------------------------------------------------------------------------------------------------------
    def link(self, update: bool) -> None:
        marker, core = self.source / CORE_MARKER, plain(self.core)
        refuse_links(self.plugins, self.project.parent)
        refuse_links(self.source, self.core)
        if marker.exists():
            refuse_links(marker, self.core)
            if os.path.normcase(marker.read_text(encoding='utf-8-sig').strip()) != os.path.normcase(core):
                raise Refused('The development Core path already points elsewhere; it is not replaced.')
        if is_link(self.target):
            if not self.target.exists() or not os.path.samefile(self.target, self.source):
                raise Refused('The existing plugin link points elsewhere; it is not replaced.')
            marker.write_text(core, encoding='utf-8')
            print(f'Development plugin already linked: {plain(self.target)} -> {plain(self.source)}')
            return
        backup = None
        if self.target.exists():
            if not update:
                raise Refused('Use --link --update to replace an installer-managed copy with a link.')
            self.check_replaceable()
            backup = self.project.parent / f'.libera-plugin-backup-{uuid.uuid4().hex}'
        self.plugins.mkdir(exist_ok=True)
        marker.write_text(core, encoding='utf-8')
        if backup:
            self.target.rename(backup)
        try:
            make_link(self.target, self.source)
        except BaseException:
            if backup:
                backup.rename(self.target)
            raise
        print(f'Development plugin linked: {plain(self.target)} -> {plain(self.source)}')
        if backup:
            print(f'Previous copy retained outside Plugins: {plain(backup)}')
        print('Core and plugin sources are live references. No build or project/configuration edit was performed.')

    def check_replaceable(self) -> None:
        """Every source of the copy is the installer's and unchanged."""
        refuse_links(self.target, self.project.parent)
        owned = self.recorded()
        for path, digest in owned.values():
            there = inside(self.target, path)
            if not there.is_file() or file_hash(there) != digest:
                raise Refused(f'Locally modified plugin file preserved; link conversion stopped: {path}')
        for file in files_below(self.target / 'Source'):
            relative = str(file.relative_to(self.target))
            if key(relative) not in owned:
                raise Refused(f'Unowned plugin source preserved; link conversion stopped: {relative}')


def make_link(link: Path, target: Path) -> None:
    """Windows: a junction, which needs no privilege and works across drives."""
    if WINDOWS:
        import _winapi
        _winapi.CreateJunction(plain(target), plain(link))
    else:
        link.symlink_to(target, target_is_directory=True)


def main() -> int:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors='backslashreplace')
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--project-path', type=Path, required=True, help='the .uproject file, or the folder with it')
    parser.add_argument('--update', action='store_true', help='update an earlier installation')
    parser.add_argument('--link', action='store_true', help='for development: link the plugin to these sources instead of copying them')
    options = parser.parse_args()
    try:
        installation = Installation(options.project_path)
        (installation.link if options.link else installation.install)(options.update)
        return 0
    except Refused as refusal:
        print(refusal, file=sys.stderr)
    except OSError as error:
        print(f'The installation stopped: {error}', file=sys.stderr)
    return 1


if __name__ == '__main__':
    sys.exit(main())
