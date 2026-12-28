#!/usr/bin/env python3
"""Places the cards of the bundled modules and samples again, after a change of the height of a card, of its pins or of the layout.

The modules that are made in code are written first, because the samples hold copies of them. Ids, values and wires stay; only the
frames and the named reroutes of a module's copy can get new ids. Each file is compared with its old content, and a second pass
must write nothing. Running it again changes nothing.

  python Tools/Relayout-Samples.py                       # builds the test program and writes the files of this checkout
  python Tools/Relayout-Samples.py --test-bin <folder>   # with a build of this checkout that is there; its copies of the files are renewed too
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
MODULES = REPOSITORY / 'Editor/Assets/Modules'
SAMPLES = REPOSITORY / 'Editor/Assets/Samples'
ARRANGEMENT = {'Comment', 'NamedRerouteDeclaration', 'NamedRerouteUsage', 'Reroute'}


def meaning(value):
    """A graph without its places, frames and reroutes, and without the wires at a reroute. An empty value is as none."""
    if isinstance(value, list):
        return [meaning(item) for item in value]
    if not isinstance(value, dict):
        return value
    value = {name: item for name, item in value.items() if name not in ('X', 'Y') and item is not None}
    if isinstance(value.get('Nodes'), list) and isinstance(value.get('Connections'), list):
        left = {node['Id'] for node in value['Nodes'] if node.get('Kind') in ARRANGEMENT}
        value['Nodes'] = [node for node in value['Nodes'] if node['Id'] not in left]
        value['Connections'] = [wire for wire in value['Connections'] if wire['SourceNodeId'] not in left and wire['TargetNodeId'] not in left]
    return {name: meaning(item) for name, item in value.items()}


def read(file: Path):
    return json.loads(file.read_text(encoding='utf-8-sig'))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--test-bin', type=Path, help='the output folder of a build of Tests/CommentImageSmokeTests.csproj')
    arguments = parser.parse_args()
    folders = [SAMPLES, *sorted((REPOSITORY / 'Samples').glob('*/effects'))]
    files = [*sorted(MODULES.glob('*.lfxgroup')), *(file for folder in folders for file in sorted(folder.glob('*.lfxproj')))]
    before = {file: file.read_bytes() for file in files}
    with tempfile.TemporaryDirectory(prefix='liberafx-relayout-', ignore_cleanup_errors=True) as scratch:
        output = arguments.test_bin.resolve() if arguments.test_bin else Path(scratch) / 'bin'
        if not arguments.test_bin:
            subprocess.run(['dotnet', 'build', str(REPOSITORY / 'Tests/CommentImageSmokeTests.csproj'), '-c', 'Release', '-nologo', '-v', 'q',
                            '-nodeReuse:false', '-o', str(output)], check=True)
        program = output / ('CommentImageSmokeTests.exe' if os.name == 'nt' else 'CommentImageSmokeTests')
        environment = {**os.environ, 'LIBERAFX_DATA_ROOT': str(Path(scratch) / 'data')}

        def run(*parts) -> str:
            done = subprocess.run([str(program), *map(str, parts)], cwd=REPOSITORY, env=environment, capture_output=True, text=True, encoding='utf-8', errors='replace')
            if done.returncode:
                raise SystemExit(f'{parts[0]} failed ({done.returncode}):\n{done.stdout}{done.stderr}')
            return done.stdout

        run('--regenerate-modules', MODULES)
        run('--relayout-samples', MODULES)
        # The program reads the modules beside it.
        for file in MODULES.glob('*.lfxgroup'):
            shutil.copy2(file, output / 'Assets/Modules' / file.name)
        for folder in folders:
            run('--relayout-samples', folder)
        again = [line for folder in [MODULES, *folders] for line in run('--relayout-samples', folder).splitlines() if line.endswith(' graphs')]
        for file in SAMPLES.glob('*.lfxproj'):
            shutil.copy2(file, output / 'Assets/Samples' / file.name)
    changed = [file for file in files if file.read_bytes() != before[file]]
    wrong = [file for file in changed if meaning(json.loads(before[file].decode('utf-8-sig'))) != meaning(read(file))]
    for file in wrong:
        file.write_bytes(before[file])
        print(f'NOT WRITTEN: {file.relative_to(REPOSITORY)}: more than the arrangement would change.')
    for line in again:
        print(f'NOT STABLE: a second pass places {line}')
    print(f'{len(changed) - len(wrong)} of {len(files)} files placed again.')
    return 1 if wrong or again else 0


if __name__ == '__main__':
    sys.exit(main())
