"""GPU particle simulation over every slot against live only (#309, docs/design/gpu-live-particles.md): ms per frame by slots,
live particles and children, in Godot, Unity and Unreal.

  python Tools/Benchmarks/measure-gpu-live.py --work <folder> --test-bin <CommentImageSmokeTests folder> --fixtures <regen-fixtures output>
      [--godot-exe <console exe> --godot-build <build dir>] [--unity-exe <Unity> --unity-project <staged project>]
      [--unreal-project <project>.uproject] [--runs 2] [--slots 1024,16384] [--alive 1,100] [--children 1,16,60]
      [--base <checkout> --base-godot-build <build dir> --base-unity-project <project> --base-unreal-project <project>.uproject]

Build the engines' plugins first (this script never builds, so nothing is compiled under the lock); an engine without its
options is left out. Everything runs in one go under the measure lock.

Each run plays a case once and then takes turns, 5 rounds of some hundred frames over every slot ("full") and live only ("live"), so
both see the same machine. With --base, another checkout that has these cases and the switch
(any commit from stage 1 on) runs in turn with this one and its rows are added as "base".
Godot also draws, so its ms hold the Render Graph; the Unity and Unreal worlds simulate without drawing.

Writes <work>/gpu-live.csv (every round) and prints one table per engine: the median ms of full and live, and the mean
difference of the paired rounds with +- 2 standard errors. "~" marks a difference that cannot be told from zero."""
import argparse
import csv
import os
import statistics
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = '.agents/skills/liberafx-local-test-suites/scripts'
ACTIVE_LIMIT = 1_000_000  # Godot's active GPU capacity; the same cases on every engine


def numbers(text: str) -> list[int]:
    return [int(part) for part in text.split(',') if part]


def cases(args: argparse.Namespace, fixtures: Path) -> str:
    """The cases as the engine tests read them."""
    found = []
    for slots in args.slots:
        for alive in args.alive:
            for children in args.children:
                if slots * children <= ACTIVE_LIMIT:
                    found.append(f'{(fixtures / f"gpu-live-{slots}-{alive}.lfxp").as_posix()}={children}')
    return ';'.join(found)


def engine_command(engine: str, checkout: Path, places: dict, args: argparse.Namespace, output: Path) -> list[str]:
    script = [sys.executable, str(checkout / SCRIPTS / {'godot': 'run-godot-smokes.py', 'unity': 'run-unity-verifications.py',
        'unreal': 'run-ue-tests.py'}[engine])]
    common = ['--fixtures', str(args.fixtures), '--output', str(output)]
    if engine == 'godot':
        return [*script, '--godot-exe', str(args.godot_exe), '--build-dir', places['godot'], *common, '--smokes', 'gpu_children_smoke',
            '--renderers', 'forward_plus']
    if engine == 'unity':
        return [*script, '--unity-exe', str(args.unity_exe), '--unity-project', places['unity'], *common, '--methods',
            'LiberaFx.Unity.Editor.LiberaGpuPoolVerification.Run']
    return [*script, '--project', places['unreal'], *common, '--filter', 'Libera.Runtime.GpuChildren.Timings']


def read_rows(output: Path, since: float) -> list[list[str]]:
    """The GPU-LIVE| lines of the run's logs, each once (a runner may keep a log twice)."""
    rows = {}
    for path in sorted(output.rglob('*')):
        if path.suffix not in ('.log', '.txt') or path.stat().st_mtime < since:
            continue
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            at = line.find('GPU-LIVE|')
            parts = line[at:].strip().split('|')[1:] if at >= 0 else []
            if len(parts) == 6:
                rows[tuple(parts[:4])] = parts
    return list(rows.values())


def table(engine: str, rows: list[dict]) -> None:
    print(f'\n{engine}: ms per frame (median), thread groups per frame')
    print('| Slots | Alive | Children | Full | Live | Live - full (paired) | Groups full -> live |')
    print('|---|---|---|---|---|---|---|')
    keys = sorted({(row['slots'], row['alive'], row['children']) for row in rows})
    for key in keys:
        here = [row for row in rows if (row['slots'], row['alive'], row['children']) == key]
        for build in sorted({row['build'] for row in here}):
            by_mode = {mode: {(row['run'], row['round']): row for row in here if row['build'] == build and row['mode'] == mode}
                for mode in ('full', 'live')}
            pairs = [by_mode['live'][at]['ms'] - by_mode['full'][at]['ms'] for at in by_mode['full'] if at in by_mode['live']]
            if not pairs:
                continue
            error = 2 * statistics.stdev(pairs) / len(pairs) ** 0.5 if len(pairs) > 1 else float('inf')
            mean = statistics.mean(pairs)
            median = {mode: statistics.median(row['ms'] for row in by_mode[mode].values()) for mode in by_mode}
            groups = {mode: statistics.median(row['groups'] for row in by_mode[mode].values()) for mode in by_mode}
            mark = ' ~' if abs(mean) <= error else ''
            name = '' if build == 'new' else f' ({build})'
            print(f'| {key[0]:,}{name} | {key[1]} % | {key[2]} | {median["full"]:.3f} | {median["live"]:.3f} | '
                f'{mean:+.3f} +- {error:.3f}{mark} | {groups["full"]:.0f} -> {groups["live"]:.0f} |')


def measure(args: argparse.Namespace) -> int:
    fixtures = args.work / 'fixtures'
    subprocess.run([str(args.test_bin / 'CommentImageSmokeTests.exe'), '--gpu-live-timing-fixtures', str(fixtures)], check=True,
        env=dict(os.environ, LIBERAFX_DATA_ROOT=str(args.work / 'data')))
    environment = dict(os.environ, LIBERAFX_GPU_LIVE_CASES=cases(args, fixtures))
    builds = [('new', ROOT, {'godot': args.godot_build, 'unity': args.unity_project, 'unreal': args.unreal_project})]
    if args.base:
        builds.append(('base', args.base, {'godot': args.base_godot_build, 'unity': args.base_unity_project,
            'unreal': args.base_unreal_project}))
    rows, failed = [], False
    for run in range(args.runs):
        for engine in ('godot', 'unity', 'unreal'):
            for build, checkout, places in builds if run % 2 == 0 else reversed(builds):
                if not places[engine]:
                    continue
                output = args.work / f'{engine}-{build}-{run}'
                output.mkdir(parents=True, exist_ok=True)
                before = max((path.stat().st_mtime for path in output.rglob('*') if path.is_file()), default=0.0)
                with open(output / 'runner.out', 'w', encoding='utf-8') as log:
                    code = subprocess.run(engine_command(engine, checkout, places, args, output), cwd=checkout, env=environment,
                        stdout=log, stderr=subprocess.STDOUT).returncode
                found = read_rows(output, before)
                print(f'{engine} {build} run {run + 1}: exit {code}, {len(found)} rounds', flush=True)
                failed = failed or code != 0 or not found
                for name, children, mode, turn, ms, groups in found:
                    _, _, slots, alive = name.split('-')
                    rows.append({'engine': engine, 'build': build, 'run': run, 'slots': int(slots), 'alive': int(alive),
                        'children': int(children), 'mode': mode, 'round': int(turn), 'ms': float(ms), 'groups': float(groups)})
    if rows:
        with open(args.work / 'gpu-live.csv', 'w', encoding='utf-8', newline='') as file:
            writer = csv.DictWriter(file, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
    for engine in ('godot', 'unity', 'unreal'):
        here = [row for row in rows if row['engine'] == engine]
        if here:
            table(engine, here)
    return 1 if failed else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--test-bin', type=Path, required=True)
    parser.add_argument('--fixtures', type=Path, required=True)
    parser.add_argument('--godot-exe', default='')
    parser.add_argument('--unity-exe', default='')
    parser.add_argument('--godot-build', default='')
    parser.add_argument('--unity-project', default='')
    parser.add_argument('--unreal-project', default='')
    parser.add_argument('--base', type=Path)
    parser.add_argument('--base-godot-build', default='')
    parser.add_argument('--base-unity-project', default='')
    parser.add_argument('--base-unreal-project', default='')
    parser.add_argument('--runs', type=int, default=2)
    parser.add_argument('--slots', type=numbers, default=[256, 1024, 4096, 16384, 65536])
    parser.add_argument('--alive', type=numbers, default=[1, 25, 75, 100])
    parser.add_argument('--children', type=numbers, default=[1, 16, 60])
    parser.add_argument('--no-lock', action='store_true', help='a trial of the script; its ms mean nothing')
    args = parser.parse_args()
    args.work = args.work.resolve()
    args.work.mkdir(parents=True, exist_ok=True)
    if args.no_lock or os.environ.get('LIBERAFX_GPU_LIVE_LOCKED') == '1':
        return measure(args)
    # Once more under the lock: the engine runners inside take their own locks as its children.
    return subprocess.run([sys.executable, str(ROOT / 'Tools/Invoke-WithEngineLock.py'), '--engine', 'measure', '--purpose',
        'GPU live particles timing (#309)', '--', sys.executable, str(Path(__file__).resolve()), *sys.argv[1:]],
        env=dict(os.environ, LIBERAFX_GPU_LIVE_LOCKED='1')).returncode


if __name__ == '__main__':
    sys.exit(main())
