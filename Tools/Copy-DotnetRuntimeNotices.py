"""Copies the third-party notices of the .NET runtimes that a self-contained publish contains (#222).

THIRD-PARTY-NOTICES.txt names these runtimes and points to the two files this writes. The published *.runtimeconfig.json name
each framework and its exact version; the notices come from that framework's runtime pack in the NuGet package folders. It fails
when they are not found, so a release cannot ship without them.

  python Tools/Copy-DotnetRuntimeNotices.py --publish-directory out/Editor --runtime-identifier win-x64 --destination out"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from liberatools import files, packaging

NOTICES = {'Microsoft.AspNetCore.App': 'aspnetcore-runtime-THIRD-PARTY-NOTICES.txt', 'Microsoft.NETCore.App': 'dotnet-runtime-THIRD-PARTY-NOTICES.txt'}


def package_folders() -> list[Path]:
    folders = [Path(os.environ['NUGET_PACKAGES'])] if os.environ.get('NUGET_PACKAGES') else []
    dotnet = shutil.which('dotnet')
    if dotnet:
        listed = subprocess.run([dotnet, 'nuget', 'locals', 'global-packages', '--list'], capture_output=True, text=True, encoding='utf-8', errors='replace').stdout
        if found := re.search(r'global-packages:\s*(.+)', listed):
            folders.append(Path(found[1].strip()))
    folders.append(Path.home() / '.nuget/packages')
    if dotnet:
        folders += [Path(dotnet).parent / 'packs', Path(dotnet).resolve().parent / 'packs']
    return list(dict.fromkeys(folders))


def included_frameworks(publish: Path) -> dict[str, str]:
    configs = sorted(publish.glob('*.runtimeconfig.json'))
    if not configs:
        raise packaging.PackagingFailed(f'No *.runtimeconfig.json in {publish} (publish self-contained first).')
    found = {framework['name']: framework['version'] for config in configs
             for framework in packaging.read_json(config)['runtimeOptions'].get('includedFrameworks', [])}
    if not found:
        raise packaging.PackagingFailed(f'{publish} is not a self-contained publish (no includedFrameworks).')
    return found


def copy_notices(publish: Path, runtime: str, destination: Path, folders: list[Path]) -> None:
    frameworks = included_frameworks(publish)
    destination.mkdir(parents=True, exist_ok=True)
    for name in sorted(frameworks.keys() & NOTICES):
        pack, version = f'{name}.Runtime.{runtime}', frameworks[name]
        places = [folder / spelled / version for folder in folders for spelled in (pack.lower(), pack)]
        found = next((file for place in places if place.is_dir() for file in place.iterdir() if file.name.upper() == 'THIRD-PARTY-NOTICES.TXT'), None)
        if not found:
            raise packaging.PackagingFailed(f"The THIRD-PARTY-NOTICES.TXT of {pack} {version} is not in: {', '.join(map(str, folders))}")
        shutil.copy2(found, destination / NOTICES[name])
        print(f'Copied the notices of {pack} {version}: {destination / NOTICES[name]}')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--publish-directory', type=files.full_path, required=True)
    parser.add_argument('--runtime-identifier', required=True, help='such as win-x64')
    parser.add_argument('--destination', type=files.full_path, required=True)
    options = parser.parse_args()
    return packaging.run_command(lambda: copy_notices(options.publish_directory, options.runtime_identifier, options.destination, package_folders()))


if __name__ == '__main__':
    sys.exit(main())
