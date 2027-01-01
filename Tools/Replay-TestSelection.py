"""Plays the .NET suites that were red in the past against today's rules of the test selection (#649).

  python Tools/Replay-TestSelection.py            one line for each recorded run; exit code 1 when a red suite is no longer selected
  python Tools/Replay-TestSelection.py --add <base> <head> <results folder> [--note <text>]
                                                  records a run: the files of base...head that concern .NET and the red suites of its summary.txt

A change of Tools/test-features.json, Tools/test-impact.json or test_selection.py is judged by this: the selection gets smaller, and
every suite that found a fault then must still be selected by the files that were changed then. Tools/selection-history.json has
the runs. Each has the files of the branch and of the commit that followed the run (the lanes test before they commit), so a suite
can count as selected through its own repair: the replay can only show that a rule loses something, not that it loses nothing.

"expected" in the file names the suites a run may miss, with the reason. Files that no map names any more are left out, and so is
Tests/Program.cs, whose rule needs the diff."""
import argparse
import json
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from liberatools import paths
from liberatools.program_switches import PROGRAM
from liberatools.test_selection import FeatureGraph, ImpactMap, Request, Selection, git_lines, git_paths

HISTORY = Path(__file__).resolve().parent / 'selection-history.json'


def unfold(folders: dict[str, list[str]]) -> list[str]:
    return [f'{folder}/{name}' if folder else name for folder, names in folders.items() for name in names]


def fold(files: list[str]) -> dict[str, list[str]]:
    folders: dict[str, list[str]] = {}
    for file in sorted(files):
        folder, _, name = file.rpartition('/')
        folders.setdefault(folder, []).append(name)
    return folders


def missed(run: dict, selection: Selection, every: set[str]) -> list[str]:
    """The red suites of a run that the selection leaves out. A suite that no longer exists cannot be missed."""
    chosen = set(selection.scope.get('dotnet', every)) if 'dotnet-smoke' in selection.reasons else set()
    return [name for name in run['red'] if name in every and name not in chosen]


def replay(repository: Path, runs: list[dict], impact: ImpactMap, graph: FeatureGraph) -> list[tuple[dict, int, list[str]]]:
    """For each run: how many .NET suites today's rules select, and the red ones they miss."""
    every, tracked, found = graph.dotnet_switches(), set(git_paths(repository, 'ls-files') or ()), []
    for run in runs:
        former = {path: owners for path, owners in run.get('former', {}).items() if all(owner in graph.features for owner in owners)}
        files = [path for path in unfold(run['files']) if path != PROGRAM and (path in tracked or path in former or graph.owners(path))]
        if not files:
            found.append((run, 0, []))
            continue
        selection = Selection(repository, impact, graph, Request(paths=files, former=former, engines=('None',), uncommitted=False))
        found.append((run, len(selection.scope.get('dotnet', every)) if 'dotnet-smoke' in selection.reasons else 0, missed(run, selection, every)))
    return found


def unexpected(run: dict, names: list[str], expected: dict[str, str]) -> list[str]:
    return [name for name in names if name not in expected and f"{run['run']} {name}" not in expected]


def add(repository: Path, impact: ImpactMap, graph: FeatureGraph, base: str, head: str, results: Path, note: str) -> dict:
    red = [line.split()[1] for line in (results / 'summary.txt').read_text(encoding='utf-8').splitlines() if line.split()[1:] and line.split()[0] != '0']
    files = git_paths(repository, 'diff', '--name-only', '--no-renames', f'{base}...{head}')
    if files is not None:
        files = [path for path in files if 'dotnet-smoke' in Selection(repository, impact, graph, Request(paths=[path], engines=('None',))).reasons]
    if files is None or not red:
        raise SystemExit('Replay-TestSelection: git does not know these commits.' if files is None else 'Replay-TestSelection: no suite was red in this run.')
    kept = set(git_lines(repository, 'ls-tree', '-r', '--name-only', head) or ())
    run = {'run': f"{subprocess.run(['git', 'log', '-1', '--format=%cs', head], cwd=repository, capture_output=True, text=True).stdout.strip()} {results.name}",
           'red': sorted(red), 'files': fold(files)}
    former = {path: owners for path in files if path not in kept and (owners := graph.owners(path))}
    return run | ({'former': former} if former else {}) | ({'note': note} if note else {})


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--add', nargs=3, metavar=('BASE', 'HEAD', 'RESULTS'))
    parser.add_argument('--note', default='')
    options = parser.parse_args()
    repository = paths.REPOSITORY
    impact, graph = ImpactMap(repository / 'Tools/test-impact.json'), FeatureGraph(repository / 'Tools/test-features.json')
    history = json.loads(HISTORY.read_text(encoding='utf-8'))
    if options.add:
        history['runs'].append(add(repository, impact, graph, options.add[0], options.add[1], Path(options.add[2]), options.note))
        write(history)
    lost = 0
    for run, count, names in replay(repository, history['runs'], impact, graph):
        new = unexpected(run, names, history['expected'])
        lost += len(new)
        print(f"{run['run']}: {len(unfold(run['files']))} files select {count} suites; red {len(run['red'])}"
              + (f", MISSED {', '.join(new)}" if new else '') + (f", expected to miss {', '.join(n for n in names if n not in new)}" if len(names) > len(new) else ''))
    print(f'FAIL: {lost} red suite(s) of the past would not be selected.' if lost else f"OK: {len(history['runs'])} red runs of the past, and every suite that was red is selected or expected.")
    return 1 if lost else 0


def write(history: dict) -> None:
    """One line for each run and folder, so that a new run is a small diff."""
    def run(entry: dict) -> str:
        files = ',\n'.join(f'      {json.dumps(folder)}: {json.dumps(names)}' for folder, names in entry['files'].items())
        rest = ', '.join(f'{json.dumps(key)}: {json.dumps(value)}' for key, value in entry.items() if key != 'files')
        return f'    {{ {rest}, "files": {{\n{files} }} }}'
    expected = ',\n'.join(f'    {json.dumps(name)}: {json.dumps(why)}' for name, why in history['expected'].items())
    HISTORY.write_text('{\n  "expected": {\n' + expected + '\n  },\n  "runs": [\n' + ',\n'.join(map(run, history['runs'])) + '\n  ]\n}\n', encoding='utf-8', newline='\n')


if __name__ == '__main__':
    sys.exit(main())
