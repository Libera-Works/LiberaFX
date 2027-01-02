"""Checks a packaged SDK folder: its manifest, the files an engine needs, and that each native library is what its name says."""
import json
import os
import re
import struct
from pathlib import Path, PurePosixPath, PureWindowsPath

from . import files, packaging
from .packaging import PackagingFailed

_DEBUG_RUNTIME = re.compile(r'(vcruntime|msvcp|ucrtbase).*d\.dll|.*clang_rt\.asan.*', re.IGNORECASE)
_MACH_O = {0xFEEDFACF, 0xCFFAEDFE, 0xCAFEBABE, 0xBEBAFECA}


def need_file(path: Path, what: str) -> Path:
    if not path.is_file():
        raise PackagingFailed(f'Missing {what}: {path}')
    return path


# --- Native libraries ------------------------------------------------------------------------------------------------------
def check_windows_library(path: Path) -> None:
    """A 64-bit DLL with exports that needs no debug or sanitizer runtime."""
    data = need_file(path, 'native Windows x64 DLL').read_bytes()

    def wrong(why: str) -> PackagingFailed:
        return PackagingFailed(f'{why}: {path}')

    def read(format: str, offset: int) -> tuple[int, ...]:
        try:
            return struct.unpack_from(f'<{format}', data, offset)
        except struct.error:
            raise wrong('The native DLL ends too early') from None
    if data[:2] != b'MZ':
        raise wrong('Invalid DOS header in native DLL')
    header = read('I', 0x3C)[0]
    if data[header:header + 4] != b'PE\0\0':
        raise wrong('Invalid PE signature in native DLL')
    machine, sections, _, _, _, optional_size, characteristics = read('HHIIIHH', header + 4)
    if machine != 0x8664:
        raise wrong(f'The native DLL is not x86-64 (machine=0x{machine:04X})')
    if not characteristics & 0x2000:
        raise wrong('The native binary is not a DLL')
    optional = header + 24
    if optional_size < 128 or read('H', optional)[0] != 0x020B:
        raise wrong('The native DLL is not PE32+')
    exports, exports_size, imports, imports_size = read('IIII', optional + 112)
    if not exports or not exports_size:
        raise wrong('The native DLL exports nothing')
    table = [read('8sIIII', optional + optional_size + 40 * number)[1:] for number in range(sections)]

    def offset(address: int) -> int | None:
        return next((raw + address - start for size, start, raw_size, raw in table if start <= address < start + max(size, raw_size)), None)
    entry = offset(imports) if imports and imports_size >= 20 else None
    while entry is not None:
        lookup, _, _, name, first = read('IIIII', entry)
        if not lookup and not name and not first:
            break
        if (place := offset(name)) is not None:
            library = data[place:data.index(b'\0', place)].decode('ascii', errors='replace')
            if _DEBUG_RUNTIME.fullmatch(library):
                raise wrong(f"The release DLL depends on the debug or sanitizer runtime '{library}'")
        entry += 20


def check_linux_library(path: Path) -> None:
    data = need_file(path, 'native Linux x64 shared library').read_bytes()[:64]
    if len(data) < 64 or data[:4] != b'\x7fELF' or data[4:6] != b'\x02\x01' or struct.unpack_from('<HH', data, 16) != (3, 0x3E):
        raise PackagingFailed(f'Not a 64-bit x86 ELF shared library: {path}')


def check_mac_library(path: Path) -> None:
    data = need_file(path, 'native macOS library').read_bytes()[:32]
    if len(data) < 32 or struct.unpack_from('<I', data)[0] not in _MACH_O:
        raise PackagingFailed(f'Not a Mach-O library: {path}')


def check_library(path: Path) -> None:
    {'.dll': check_windows_library, '.so': check_linux_library, '.dylib': check_mac_library}[path.suffix](path)


# --- The published editor and converter (#333) ------------------------------------------------------------------------------
_READY_TO_RUN, _COMPONENT, _OWNER_COMPOSITE = 0x00525452, 0x20, 116   # 'RTR'; a flag and a section type of the ReadyToRun header


def composite_of(where: str, data: bytes) -> str | None:
    """The composite image that holds the machine code of a .NET assembly: '' when it has none or its own; None for a native library."""
    if data[:2] != b'MZ':
        return None
    try:
        pe, = struct.unpack_from('<I', data, 0x3C)
        sections, optional_size = struct.unpack_from('<H12xH', data, pe + 6)
        optional = pe + 24
        directories = optional + (112 if struct.unpack_from('<H', data, optional)[0] == 0x020B else 96)
        table = [struct.unpack_from('<IIII', data, optional + optional_size + 40 * number + 8) for number in range(sections)]

        def offset(address: int) -> int:
            return next(raw + address - start for size, start, raw_size, raw in table if start <= address < start + max(size, raw_size))
        cli, = struct.unpack_from('<I', data, directories + 14 * 8)
        if not cli:
            return None
        native, = struct.unpack_from('<I', data, offset(cli) + 64)
        if not native:
            return ''
        header = offset(native)
        signature, flags, entries = struct.unpack_from('<I4xII', data, header)
        if signature != _READY_TO_RUN or not flags & _COMPONENT:
            return ''
        for number in range(entries):
            kind, address, size = struct.unpack_from('<III', data, header + 16 + 12 * number)
            if kind == _OWNER_COMPOSITE:
                return data[offset(address):offset(address) + size].rstrip(b'\0').decode()
    except (struct.error, StopIteration):
        raise PackagingFailed(f'Not a whole Windows or .NET library: {where}') from None
    return ''


class PublishedProgram:
    """A published program, file by file: it is self-contained, every assembly beside it has its machine code in the program's
    composite image, and it carries no debug symbols but those of our own assemblies (crash reports name lines by them)."""

    def __init__(self, name: str):
        self.name, self.configs, self.owners, self.symbols = name, {}, {}, []

    def add(self, path: str, data: bytes) -> None:
        """A file, by its path in the program's folder with forward slashes."""
        if path.endswith('.pdb') and not PurePosixPath(path).name.startswith(('LiberaFx.', 'LiberaFxConverter.')):
            self.symbols.append(path)
        if '/' in path:
            return   # only what is beside the program belongs to its image: plugins have their own folders
        if path.endswith('.runtimeconfig.json'):
            self.configs[path.removesuffix('.runtimeconfig.json')] = json.loads(data.decode('utf-8-sig'))
        elif path.endswith('.dll') and (owner := composite_of(f'{self.name}/{path}', data)) is not None:
            self.owners[path] = owner

    def check(self) -> str:
        if len(self.configs) != 1:
            raise PackagingFailed(f'{self.name}: a published program has one *.runtimeconfig.json, not {len(self.configs)}')
        (program, config), = self.configs.items()
        composite, assemblies = f'{program}.r2r.dll', dict(self.owners)
        if not config['runtimeOptions'].get('includedFrameworks'):
            raise PackagingFailed(f'{self.name}: is not self-contained')
        if assemblies.pop(composite, None) is None:
            raise PackagingFailed(f'{self.name}: has no composite ReadyToRun image {composite}')
        if other := sorted(name for name, owner in assemblies.items() if owner != composite):
            raise PackagingFailed(f"{self.name}: {len(other)} of {len(assemblies)} assemblies are not compiled into {composite}: {', '.join(other[:10])}")
        if not assemblies:
            raise PackagingFailed(f'{self.name}: has no .NET assemblies')
        if self.symbols:
            raise PackagingFailed(f"{self.name}: has debug symbols of others: {', '.join(sorted(self.symbols)[:10])}")
        return f'{self.name}: {len(assemblies)} assemblies are compiled into {composite}.'


def check_published_program(folder: Path) -> str:
    program = PublishedProgram(folder.name)
    for file in sorted(folder.rglob('*')):
        if file.is_file() and file.suffix in ('.dll', '.json', '.pdb'):
            program.add(file.relative_to(folder).as_posix(), file.read_bytes())
    return program.check()


def check_no_shader_compiler(folder: Path) -> None:
    """The compiler that checks a project's shader functions (#327) is not shipped: the user gets it from its publisher."""
    if there := sorted(file.relative_to(folder).as_posix() for file in folder.rglob('*') if file.name.lower() in ('dxcompiler.dll', 'dxil.dll')):
        raise PackagingFailed(f"{folder.name}: does not ship the shader compiler, but has {', '.join(there)}.")


def check_samples(editor: Path, source: Path) -> str:
    """The published editor has every file of the sample project with nodes of its own (#329), and no other."""
    name = 'Samples/NodePack.Studio'
    wanted, there = ({file.relative_to(root).as_posix(): file.read_bytes() for file in (root / name).rglob('*') if file.is_file()} for root in (source, editor))
    if not wanted:
        raise PackagingFailed(f'The repository has no {name}: {source}')
    if wrong := sorted(path for path in wanted.keys() | there.keys() if wanted.get(path) != there.get(path)):
        raise PackagingFailed(f"{editor.name}: missing, changed or additional files of the sample: {', '.join(wrong[:10])}")
    return f'{editor.name}: {len(there)} files of {name}.'


# --- The packaged folders --------------------------------------------------------------------------------------------------
def check_manifest(source: Path, engine: str) -> dict:
    """Every file the manifest names is there with its bytes, and no other file is."""
    manifest = packaging.read_json(need_file(source / 'sdk-manifest.json', 'SDK source manifest'))
    if manifest['engine'] != engine:
        raise PackagingFailed(f"The SDK manifest is for '{manifest['engine']}', not '{engine}'.")
    if not manifest.get('files'):
        raise PackagingFailed('The SDK manifest names no files.')
    for entry in manifest['files']:
        path = entry['path']
        if '\\' in path or PureWindowsPath(path).anchor or '..' in PurePosixPath(path).parts:
            raise PackagingFailed(f'A manifest path must be relative, with forward slashes: {path}')
        if packaging.sha256(need_file(source / path, 'file of the SDK manifest')) != entry['sha256']:
            raise PackagingFailed(f'The bytes of a file differ from the SDK manifest: {path}')
    there = {Path(folder, name).relative_to(source).as_posix() for folder, _, names in os.walk(source) for name in names}
    if more := there - {entry['path'] for entry in manifest['files']} - {'sdk-manifest.json'}:
        raise PackagingFailed(f"Files that the SDK manifest does not name: {', '.join(sorted(more)[:10])}")
    return manifest


def meta_platforms(meta: Path) -> set[str]:
    """The platforms a native plugin is on for, by its .meta: 'Editor', 'Win64' ..."""
    return {name for name, on in re.findall(r'- first:\s+\w+: *(\w*)\s+second:\s+enabled: (\d)', meta.read_text(encoding='utf-8')) if on == '1'}


def check_preview_apart(library: Path, meta: Path) -> None:
    """#574: what talks with the LIBERA FX editor is a library of its own, for the Unity editor only. No game gets it, and the library of
    the games does not contain it: an exported name stands as text in every kind of library."""
    preview, platforms = 'liberafx_live_preview' in library.name, meta_platforms(meta)
    if (b'libera_live_preview_create' in library.read_bytes()) != preview:
        raise PackagingFailed(f"The library {'has no' if preview else 'contains the'} live preview: {library}")
    if preview and platforms != {'Editor'}:
        raise PackagingFailed(f"The live preview library is for the Unity editor only, but its .meta names {', '.join(sorted(platforms)) or 'nothing'}: {meta}")
    if not preview and not platforms - {'Editor'}:
        raise PackagingFailed(f'The .meta of the runtime library names no player: {meta}')


def check_unity(folder: Path) -> None:
    for name in ('VERSION.json', 'LICENSE', 'package.json', 'USAGE.txt', 'GPU-USAGE.txt', 'Runtime/LiberaFx.Unity.asmdef', 'Editor/LiberaFx.Unity.Editor.asmdef'):
        need_file(folder / name, 'file of the Unity package')
    if (name := packaging.read_json(folder / 'package.json')['name']) != folder.name:
        raise PackagingFailed(f'Unexpected Unity package name: {name}')
    if (folder / 'Editor/Tests').exists():
        raise PackagingFailed('The copy-ready Unity package must not include the internal Editor/Tests.')
    wanted = packaging.COPY_READY['Unity']
    for place in (*wanted.required.values(), *wanted.optional.values()):
        library, meta = folder / place, folder / f'{place}.meta'
        if library.exists() or place in wanted.required.values():
            check_library(library)
            need_file(meta, '.meta of a native plugin')
            check_preview_apart(library, meta)
        elif meta.exists():
            raise PackagingFailed(f'A .meta without its library: {meta}')


def check_godot(folder: Path) -> None:
    wanted = packaging.COPY_READY['Godot']
    if not any((folder / 'samples').rglob('*.tscn')):
        raise PackagingFailed(f"Missing scene in the samples of the Godot addon: {folder / 'samples'}")
    source = folder.parent / 'Source/Plugins/Godot'
    for item in ('VERSION.json', 'LICENSE', *(item for item in wanted.items if item != 'samples'), 'liberafx.gdextension'):
        inside = [file.relative_to(source) for file in (source / item).rglob('*') if file.is_file()] if (source / item).is_dir() else [item]
        for name in inside or [item]:
            need_file(folder / name, 'file of the Godot addon')
    text = (folder / 'liberafx.gdextension').read_text(encoding='utf-8')
    if not re.search(r'entry_symbol\s*=\s*"liberafx_godot_init"', text):
        raise PackagingFailed('liberafx.gdextension lacks entry_symbol = "liberafx_godot_init".')
    for system, required in (('windows.{}.x86_64', True), ('linux.{}.x86_64', False), ('macos.{}.arm64', False)):
        libraries = []
        for kind in ('debug', 'release'):
            entry = re.search(rf'^{re.escape(system.format(kind))}\s*=\s*"([^"]+)"', text, re.MULTILINE)
            if not entry:
                raise PackagingFailed(f'liberafx.gdextension lacks the library of {system.format(kind)}.')
            libraries.append(folder / entry[1].lstrip('./\\'))
        if not required and not any(library.exists() for library in libraries):
            continue
        for library, preview in zip(libraries, (True, False)):
            check_library(library)
            # #574: a release export has no code that talks with the LIBERA FX editor.
            if (b'LiberaPreviewConnection' in library.read_bytes()) != preview:
                raise PackagingFailed(f"The library {'has no' if preview else 'for release exports contains the'} live preview: {library}")


RUNTIME_MODULES = {'LiberaRuntimeCore', 'LiberaGpuRuntime', 'LiberaRuntimeForUnreal'}


def check_unreal_descriptor(text: bytes) -> None:
    """A prebuilt plugin is off until a project turns it on: only then Unreal packages a project without code together with the plugin (#522).
    A shipping game does not get the module that talks with the editor, and no game one for the editor, for uncooked projects or for tests (#574)."""
    try:
        descriptor = json.loads(text.decode('utf-8-sig'))
        enabled = descriptor.get('EnabledByDefault')
    except ValueError as error:
        raise PackagingFailed(f'The .uplugin cannot be read: {error}') from error
    if enabled is not False:
        raise PackagingFailed(f'The .uplugin needs "EnabledByDefault": false, not {json.dumps(enabled)}.')
    preview = [module for module in descriptor.get('Modules', ()) if module.get('Name') == 'LiberaLivePreview']
    if len(preview) != 1 or 'Shipping' not in preview[0].get('TargetConfigurationDenyList', ()):
        raise PackagingFailed('The .uplugin must have the module LiberaLivePreview once, with "Shipping" in its TargetConfigurationDenyList.')
    in_game = {module.get('Name') for module in descriptor['Modules'] if module.get('Type') not in ('Editor', 'UncookedOnly')} - {'LiberaLivePreview'}
    if in_game != RUNTIME_MODULES:
        raise PackagingFailed(f'The .uplugin must give a game the modules {sorted(RUNTIME_MODULES)}, not {sorted(map(str, in_game))}: the others are of the type Editor or UncookedOnly.')


# The samples inside a plugin (#287): everybody who takes the plugin gets them, also into their project's repository. Large assets
# of an engine belong in the editor's samples or in the guide. Bytes unpacked, for one plugin.
SAMPLES_LIMIT = 8 << 20
SAMPLES = {'Unity': 'Samples~', 'Godot': 'samples', 'Unreal': 'Content/Samples'}


def check_sample_size(sizes: dict[str, int], folder: str, engine: str) -> None:
    """sizes: bytes by path with /; folder: the plugin's own."""
    here = {name: size for name, size in sizes.items() if name.startswith(f'{folder}/{SAMPLES[engine]}/')}
    if (total := sum(here.values())) > SAMPLES_LIMIT:
        largest = max(here, key=here.get)
        raise PackagingFailed(f'The samples in the {engine} plugin have {total:,} bytes, more than {SAMPLES_LIMIT:,}; the largest is {largest} ({here[largest]:,})')


def check_artifact(artifact: Path, engine: str) -> str:
    """A whole artifact as build.yml uploads it; says what was verified."""
    artifact = Path(files.long_path(artifact))
    if engine == 'Core':
        return f"Verified the Core SDK manifest ({len(check_manifest(artifact, engine)['files'])} files)."
    manifest = check_manifest(artifact / 'Source', engine)
    version = packaging.read_json(need_file(artifact / 'VERSION.json', 'VERSION.json of the artifact'))
    if version['engine'] != engine or version['sourceRevision'] != manifest['sourceRevision']:
        raise PackagingFailed('VERSION.json of the artifact does not match Source/sdk-manifest.json.')
    folder = packaging.COPY_READY[engine].folder
    (check_unity if engine == 'Unity' else check_godot)(artifact / folder)
    return f"Verified the {engine} distribution ({len(manifest['files'])} source files and {folder})."
