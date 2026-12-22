"""How long the editor takes to open a large graph (#364): the first time in a session, and later. Builds of the test program
take turns, so a busy moment of the machine meets all of them; still, use a quiet machine for the milliseconds. The memory
allocated and the collections hardly depend on the machine.

  dotnet build Tests/CommentImageSmokeTests.csproj -c Release -o <folder>        as a developer builds it
  dotnet publish Tests/CommentImageSmokeTests.csproj -c Release -r win-x64 --self-contained true
      -p:PublishReadyToRun=true -p:PublishReadyToRunComposite=true -o <folder>    as a release is built
  python Tools/Measure-GraphOpening.py <folder before> <folder after> --rounds 5
  python Tools/Measure-GraphOpening.py <folder> --setting DOTNET_TieredPGO=1     the same build with and without a setting
"""
import argparse
import os
import re
import statistics
import subprocess
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

from liberatools import crash_dialogs, files

ROOT = Path(__file__).resolve().parents[1]
LINE = re.compile(r'round (\d+) visit (\d+): .* model (\d+), .* all (\d+) ms; processor (\d+) ms, .* allocated (\d+) MB, (\d+) collections')
COLUMNS = ('model ms', 'all ms', 'processor ms', 'MB', 'collections')
VISITS = {('0', '0'): 'first graph of the session', ('0', '1'): 'the same graph again', ('1', '0'): 'in a second window'}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folders', nargs='+', type=files.full_path, help='builds of the test program')
    parser.add_argument('--rounds', type=int, default=5)
    parser.add_argument('--setting', help='NAME=value: run each build also with this environment variable')
    parser.add_argument('--project', type=files.full_path, default=ROOT / 'Editor/Assets/Samples/CpuDroneShowBreak.lfxproj')
    parser.add_argument('--path', default='Drones/Update', help='the names of the nodes down to the graph')
    options = parser.parse_args()
    crash_dialogs.disable_crash_dialogs()
    results: dict[tuple, list] = defaultdict(list)
    runs = [(folder, setting) for folder in options.folders for setting in ([None, options.setting] if options.setting else [None])]
    with tempfile.TemporaryDirectory(prefix='liberafx-open-', ignore_cleanup_errors=True) as data:
        for round_number in range(options.rounds):
            for folder, setting in runs if round_number % 2 == 0 else reversed(runs):
                program = folder / ('CommentImageSmokeTests.exe' if sys.platform == 'win32' else 'CommentImageSmokeTests')
                environment = dict(os.environ, LIBERAFX_DATA_ROOT=data)
                if setting:
                    name, value = setting.split('=', 1)
                    environment[name] = value
                done = subprocess.run([str(program), '--graph-open-times', str(options.project), options.path],
                                      env=environment, capture_output=True, text=True, encoding='utf-8', errors='replace')
                found = LINE.findall(done.stdout)
                if done.returncode or not found:
                    print(done.stdout, done.stderr, sep='\n')
                    return 1
                for number, visit, *values in found:
                    if (number, visit) in VISITS:
                        results[folder, setting, VISITS[number, visit]].append([int(value) for value in values])
    for what in VISITS.values():
        print(what)
        for folder, setting in runs:
            medians = [statistics.median(column) for column in zip(*results[folder, setting, what])]
            print('  ' + ', '.join(f'{name} {value:g}' for name, value in zip(COLUMNS, medians)), f'| {folder.name} {setting or ""}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
