#!/usr/bin/env python3
"""Writes the files through which the Unreal plugin compiles Core: one LbUnreal<Name>.cpp for each source in Core/Source.

    python Tools/Write-CoreWrappers.py [--check]

Run it after a Core source was added, renamed or removed. Nobody writes such a file by hand. The C ABI (LbInterop*.cpp) gets
none. A source in Core/Source/Live/Preview gets its file in the module LiberaLivePreview, which a shipping game does not have.
--check writes nothing and fails when one is missing, different or left over, and when no CMake file of Core names a source: Unity
and Godot compile what CMake names.
"""
import argparse
import re
import sys
from pathlib import Path

from liberatools.core_wrappers import CORE, PREVIEW_FOLDER, RUNTIME_FOLDER, wrapper_of

ROOT = Path(__file__).resolve().parent.parent
COMMAND = 'python Tools/Write-CoreWrappers.py'
INCLUDES_SOURCE = re.compile(r'^\s*#\s*include\s*"[^"]+\.cpp"', re.MULTILINE)
INCLUDES_WINDOWS = re.compile(r'^\s*#\s*include\s*<(?:windows|winsock2)\.h>', re.MULTILINE | re.IGNORECASE)


def text_of(source: str, code: str) -> str:
    """The wrapper of a Core source (from Core/Source) with this code."""
    include = f'#include "{source}"\n'
    if INCLUDES_WINDOWS.search(code):  # Unreal has its own names for the types of windows.h
        guard = '#if PLATFORM_WINDOWS\n#include "Windows/{}WindowsPlatformTypes.h"\n#endif\n'
        include = guard.format('Allow') + include + guard.format('Hide')
    return '#include "HAL/Platform.h"\n' + include


def wrappers(root: Path) -> dict[str, str]:
    """Path -> text of every wrapper that Core needs."""
    sources = {file.relative_to(root).as_posix(): file for file in sorted((root / CORE).rglob('*.cpp'))}
    return {wrapper: text_of(source.removeprefix(f'{CORE}/'), file.read_text(encoding='utf-8-sig'))
            for source, file in sources.items() if (wrapper := wrapper_of(source))}


def there(root: Path) -> tuple[dict[str, str], list[str]]:
    """Path -> text of every LbUnreal*.cpp of the plugin, and the other files of its two modules that include a source."""
    written, by_hand = {}, []
    for folder in (RUNTIME_FOLDER, PREVIEW_FOLDER):
        for file in sorted((root / folder).rglob('*.cpp')):
            path, text = file.relative_to(root).as_posix(), file.read_text(encoding='utf-8-sig')
            if file.name.startswith('LbUnreal'):
                written[path] = text
            elif INCLUDES_SOURCE.search(text):
                by_hand.append(path)
    return written, by_hand


def not_in_cmake(root: Path) -> list[str]:
    """The Core sources that Core's own CMake files do not name. A file below Core/Source names them from its own folder."""
    core, named = root / 'Core', set()
    for file in (core / 'CMakeLists.txt', *sorted((root / CORE).rglob('*.cmake'))):
        for name in re.findall(r'[^\s"()]+\.cpp\b', re.sub(r'#.*', '', file.read_text(encoding='utf-8-sig'))):
            own = re.sub(r'^\$\{CMAKE_CURRENT_LIST_DIR\}/', '', name)
            named.add(((file.parent if own != name else core) / re.sub(r'^\$\{CMAKE_CURRENT_SOURCE_DIR\}/', '', own)).resolve())
    return [file.relative_to(root).as_posix() for file in sorted((root / CORE).rglob('*.cpp')) if file.resolve() not in named]


def problems(root: Path) -> tuple[list[str], list[str]]:
    """What this script repairs, and what only a person can."""
    wanted, (written, by_hand) = wrappers(root), there(root)
    repaired = [f'missing: {path}' for path in wanted if path not in written] + \
        [f'different: {path}' for path, text in written.items() if path in wanted and text != wanted[path]] + \
        [f'left over, no Core source belongs to it: {path}' for path in written if path not in wanted]
    return repaired, [f'{path} includes a Core source by hand, so Unreal compiles that source twice: take the include out' for path in by_hand] + \
        [f'{path} is in no CMake file of Core, so Unity and Godot do not get it: name it in Core/CMakeLists.txt or the .cmake file of its folder'
         for path in not_in_cmake(root)]


def write(root: Path) -> list[str]:
    """Writes, and removes what is left over. Returns what it did."""
    wanted, (written, _), done = wrappers(root), there(root), []
    for path, text in wanted.items():
        if written.get(path) != text:
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_text(text, encoding='utf-8', newline='\n')
            done.append(f'written: {path}')
    for path in written.keys() - wanted.keys():
        (root / path).unlink()
        done.append(f'removed: {path}')
    return sorted(done)


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ['Tools/Write-CoreWrappers.py', 'Tools/liberatools/core_wrappers.py', 'Core/CMakeLists.txt', f'{CORE}/**/*.cmake', f'{CORE}/**/*.cpp',
            f'{RUNTIME_FOLDER}/**/*.cpp', f'{PREVIEW_FOLDER}/**/*.cpp']


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='fail when the files are not as this script writes them')
    options = parser.parse_args()
    if not options.check:
        print('\n'.join(write(ROOT)) or 'Every wrapper was up to date.')
    repaired, by_person = problems(ROOT)
    for line in (*repaired, *by_person):
        print(line, file=sys.stderr)
    if repaired:
        print(f"{len(repaired)} of the Unreal plugin's wrappers of Core are not up to date. This repairs them: {COMMAND}", file=sys.stderr)
    if options.check and not repaired and not by_person:
        print(f'{len(wrappers(ROOT))} Core sources have their wrapper in the Unreal plugin, and CMake names every source.')
    return 1 if repaired or by_person else 0


if __name__ == '__main__':
    sys.exit(main())
