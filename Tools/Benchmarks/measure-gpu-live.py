"""Times GPU particles: ms per frame of GPU particle packages in Godot, Unity and Unreal, for one build or for two builds in turn
(#225, docs/design/particle-layout.md §4.4; #309, docs/design/gpu-live-particles.md).

  python Tools/Benchmarks/measure-gpu-live.py --work <folder> --test-bin <CommentImageSmokeTests folder> --fixtures <regen-fixtures output>
      [--godot-exe <console exe> --godot-build <build dir>] [--unity-exe <Unity> --unity-project <staged project>]
      [--unreal-project <project>.uproject] [--engines godot,unity,unreal]
      [--plan layout|live|all|model] [--cases 1024:100:1,16384:2:60:curl] [--packages <name>=<file>.lfxp[:children],...]
      [--modes spawn] [--drawn] [--runs 4] [--warmup 300]
      [--base <checkout> --base-test-bin <folder> --base-fixtures <folder> [--base-packages <name>=<file>.lfxp,...]
       [--interpreter <json>] [--base-interpreter <json>]
       --base-godot-build <build dir> --base-unity-project <project> --base-unreal-project <project>.uproject]

Build the engines' plugins first (this script never builds, so nothing is compiled under the lock); an engine without its
options is left out. Everything runs in one go under the measure lock.

Cases: --plan layout (default) is the list of #225: memory speed, many small effects, dead slots, the solver, named values, sorting.
--plan live is the list of #309 (slots, live percent, children); --plan all adds its whole grid.
--plan model: a ball at rest and as a Vertex Animation (#351), 1 and 100 times 16 of them; use it with --drawn. --cases names such cases instead;
--packages adds any other package (with --cases or --packages alone, no plan runs). Children are fired by the signal "Child" and may
be left out (0: the package as it plays). A package must keep its number of living particles for the whole run; --warmup frames of
1/60 s pass before the first round. A relative package path is looked up in the files the script has just written with --test-bin,
then in --fixtures: each build gets the packages of its own converter, because a changed format refuses the other's.

Modes: spawn = as shipped (Spawn runs over its range); full = a thread for every slot in Spawn too; apart = as shipped, but drawn one
system after the other, without the shared stages of #336 (Unity and Unreal, with --drawn). Each case plays once and then takes 5 rounds of some hundred frames in every mode in turn.

--base: another checkout that has this version of the engine tests. The two builds take turns, first one and then the other first;
each run starts the engines anew, so at least 4 runs are the default. The table then shows new - base.

--interpreter, --base-interpreter: the project's own interpreter for that build (Godot, #326; LiberaFxConverter shaders --project). The base may
be the same checkout and build then.

--drawn also times Unity and Unreal with a 512 x 512 view, after the simulation alone (Godot always draws).

Writes <work>/gpu-live.csv (every round) and prints tables per engine. CPU is the time until the frame is submitted (Godot: the
players' time on the main thread); the rest is the wait for the GPU. Differences are means with their 95 % interval; "~" marks one
that cannot be told from zero. Two builds are compared run by run (rounds of one start of an engine are not independent), two modes
of one build round by round."""
import argparse
import csv
import os
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = '.agents/skills/liberafx-local-test-suites/scripts'
ENGINES = ('godot', 'unity', 'unreal')
ACTIVE_LIMIT = 1_000_000  # Godot's active GPU capacity; the same cases on every engine
CASES_A_START = 12  # one start of an engine stays within its time limit
# Student's t for a 95 % interval, by the number of values - 1; about 2 from there on.
T95 = [12.71, 4.30, 3.18, 2.78, 2.57, 2.45, 2.36, 2.31, 2.26, 2.23, 2.20, 2.18, 2.16, 2.14, 2.13, 2.12, 2.11, 2.10, 2.09]

# Name, package, children. The population of each is steady: life 2 s with a steady rate, or longer than the run.
LAYOUT = [
    ('memory speed 100k', 'gpu-live-100000-100-curl.lfxp', 1),
    ('lane operations 100k', 'gpu-live-100000-100-math.lfxp', 1),
    ('small effects x64', 'gpu-live-256-100.lfxp', 64),
    ('dead slots x1', 'gpu-live-16384-1.lfxp', 1),
    ('dead slots x60', 'gpu-live-16384-1.lfxp', 60),
    ('dead slots x60 heavy Update', 'gpu-live-16384-2-curl.lfxp', 60),
    ('solver rope', 'gpu-constraint/gpu-constraint-rope.lfxp', 0),
    ('solver cloth', 'gpu-constraint/gpu-constraint-cloth.lfxp', 0),
    ('solver ropes 16k', 'gpu-constraint-ropes-16384.lfxp', 0),
    ('many named values', 'gpu-live-named.lfxp', 0),
    ('sorted x16', 'draw-order/gpu-children-sorted.lfxp', 16),
]
# #351: what a Vertex Animation costs beside the same model at rest.
MODEL = [(f'{kind} model x{count}', f'gpu-live-model-{kind}.lfxp', count) for count in (1, 100) for kind in ('still', 'moving')]
# #309: slots, live percent, children, program (none: the default one, its live particles side by side; curl: a heavy Update, its
# live particles spread over every thread group; curlarc: the same Update, they are side by side).
LIVE = [(4096, 100, 1), (16384, 1, 60), (16384, 2, 60, 'curl'), (16384, 2, 60, 'curlarc'), (16384, 10, 60, 'curl'),
    (1024, 100, 1), (16384, 100, 1), (1024, 1, 1), (4096, 1, 1), (65536, 100, 1), (256, 100, 16),
    (16384, 1, 1), (4096, 100, 16), (65536, 1, 1), (1024, 25, 16)]
GRID = [(slots, alive, children) for slots in (256, 1024, 4096, 16384, 65536) for alive in (1, 25, 75, 100) for children in (1, 16, 60)
    if slots * children <= ACTIVE_LIMIT]


def live_case(slots: int, alive: int, children: int, *program: str) -> tuple[str, str, int]:
    name = '-'.join(['gpu-live', str(slots), str(alive), *program])
    return name, name + '.lfxp', children


def package(text: str) -> tuple[str, str, int]:
    """<name>=<file>.lfxp[:children]; the file may hold a drive's colon."""
    name, found, rest = text.partition('=')
    file, _, children = rest.rpartition(':')
    if not children.isdigit():
        file, children = rest, '0'
    if not found or not name or not file.endswith('.lfxp'):
        raise argparse.ArgumentTypeError(f'"{text}" is not <name>=<file>.lfxp[:children].')
    return name, file, int(children)


def packages(text: str) -> list[tuple[str, str, int]]:
    return [package(part) for part in text.split(',') if part]


def listed(text: str, known: tuple) -> list[str]:
    parts = [part for part in text.split(',') if part]
    if not parts or set(parts) - set(known):
        raise argparse.ArgumentTypeError(f'"{text}": use {", ".join(known)}.')
    return parts


def planned(args: argparse.Namespace) -> list[tuple[str, str, int]]:
    found = []
    if args.cases:
        found = [live_case(*(int(part) if part.isdigit() else part for part in case.split(':'))) for case in args.cases.split(',')]
    elif args.plan == 'model':
        found = list(MODEL)
    elif args.plan == 'layout' or not (args.plan or args.packages):
        found = list(LAYOUT)
    elif args.plan:
        found = [live_case(*case) for case in (LIVE if args.plan == 'live' else [*LIVE, *(case for case in GRID if case not in LIVE)])]
    found += args.packages
    # A row names only the file and the children.
    seen: dict[tuple, str] = {}
    for name, file, children in found:
        if seen.setdefault((Path(file).stem, children), name) != name or sum(other[0] == name for other in found) > 1:
            raise SystemExit(f'Two cases have the same name, or the same file name and children: {name}.')
    return found


class Build:
    """One side of the measurement: its checkout, its packages and its engine builds."""

    def __init__(self, name: str, checkout: Path, test_bin: Path, fixtures: Path, own: list[tuple], places: dict[str, str], work: Path, interpreter: Path | None):
        self.name, self.checkout, self.test_bin, self.fixtures, self.places = name, checkout, test_bin, fixtures, places
        self.interpreter = interpreter.as_posix() if interpreter else ''
        self.own = {label: file for label, file, _ in own}
        self.written = work / f'fixtures-{name}'
        self.data = work / f'data-{name}'

    def write(self) -> None:
        subprocess.run([str(self.test_bin / 'CommentImageSmokeTests.exe'), '--gpu-live-timing-fixtures', str(self.written)], check=True,
            cwd=self.checkout, env=dict(os.environ, LIBERAFX_DATA_ROOT=str(self.data)))

    def file(self, name: str, file: str) -> Path:
        file = self.own.get(name, file)
        for found in (self.written / file, self.fixtures / file):  # an absolute path stays as it is
            if found.is_file():
                return found
        raise SystemExit(f'{self.name}: no {file} in {self.written} or {self.fixtures} (case "{name}").')

    def command(self, engine: str, args: argparse.Namespace, output: Path) -> list[str]:
        script = [sys.executable, str(self.checkout / SCRIPTS / {'godot': 'run-godot-smokes.py', 'unity': 'run-unity-verifications.py',
            'unreal': 'run-ue-tests.py'}[engine])]
        common = ['--fixtures', str(self.fixtures), '--output', str(output)]
        if engine == 'godot':
            return [*script, '--godot-exe', args.godot_exe, '--build-dir', self.places['godot'], *common, '--smokes', 'gpu_children_smoke',
                '--renderers', 'forward_plus']
        if engine == 'unity':
            return [*script, '--unity-exe', args.unity_exe, '--unity-project', self.places['unity'], *common, '--methods',
                'LiberaFx.Unity.Editor.LiberaGpuPoolVerification.Run']
        return [*script, '--project', self.places['unreal'], *common, '--filter', 'Libera.Runtime.GpuChildren.Timings']


def read_rows(output: Path, since: float) -> list[list[str]]:
    """The GPU-LIVE| lines of the run's logs, each once (a runner may keep a log twice)."""
    rows = {}
    for path in sorted(output.rglob('*')):
        if path.suffix not in ('.log', '.txt') or path.stat().st_mtime < since:
            continue
        for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
            at = line.find('GPU-LIVE|')
            parts = line[at:].strip().split('|')[1:] if at >= 0 else []
            if len(parts) == 7:
                rows[tuple(parts[:4])] = parts
    return list(rows.values())


def difference(values: list[float]) -> str:
    if not values:
        return '-'
    mean = statistics.mean(values)
    if len(values) < 2:
        return f'{mean:+.3f} (1 run)'
    error = (T95[len(values) - 2] if len(values) - 2 < len(T95) else 2.0) * statistics.stdev(values) / len(values) ** 0.5
    return f'{mean:+.3f} +- {error:.3f}{" ~" if abs(mean) <= error else ""}'


VALUES = {'ms': lambda row: row['ms'], 'CPU': lambda row: row['cpu'], 'GPU wait': lambda row: row['ms'] - row['cpu']}


def of_runs(rows: list[dict], value) -> dict[int, float]:
    """The median of each run's rounds."""
    return {run: statistics.median(value(row) for row in rows if row['run'] == run) for run in sorted({row['run'] for row in rows})}


def report(engine: str, rows: list[dict], compared: bool) -> None:
    case = lambda row: (row['case'], row['children'], row['drawn'], row['mode'])  # noqa: E731
    keys = list(dict.fromkeys(case(row) for row in rows))
    print(f'\n{engine}: ms per frame')
    if compared:
        print('| Case | Children | Drawn | Mode | Base | New | New - base | % | CPU | GPU wait | Groups base -> new |')
        print('|---|---|---|---|---|---|---|---|---|---|---|')
    else:
        print('| Case | Children | Drawn | Mode | ms | Runs, least to most | CPU | GPU wait | Groups |')
        print('|---|---|---|---|---|---|---|---|---|')
    for key in keys:
        here = {build: [row for row in rows if case(row) == key and row['build'] == build] for build in ('base', 'new')}
        head = f'| {key[0]} | {key[1]} | {"yes" if key[2] else "no"} | {key[3]} | '
        if not compared:
            runs = {name: of_runs(here['new'], value) for name, value in VALUES.items()}
            middle = {name: statistics.median(found.values()) for name, found in runs.items()}
            print(head + f'{middle["ms"]:.3f} | {min(runs["ms"].values()):.3f} to {max(runs["ms"].values()):.3f} | {middle["CPU"]:.3f} | '
                f'{middle["GPU wait"]:.3f} | {statistics.median(row["groups"] for row in here["new"]):.0f} |')
            continue
        if not here['base'] or not here['new']:
            continue  # the other build has not run yet
        runs = {name: (of_runs(here['base'], value), of_runs(here['new'], value)) for name, value in VALUES.items()}
        pairs = {name: [new[run] - base[run] for run in base if run in new] for name, (base, new) in runs.items()}
        base, new = (statistics.median(found.values()) for found in runs['ms'])
        percent = f'{100 * statistics.mean(pairs["ms"]) / base:+.1f}' if pairs['ms'] and base else '-'
        print(head + f'{base:.3f} | {new:.3f} | {difference(pairs["ms"])} | {percent} | {difference(pairs["CPU"])} | '
            f'{difference(pairs["GPU wait"])} | ' + ' -> '.join(f'{statistics.median(row["groups"] for row in here[build]):.0f}'
            for build in ('base', 'new')) + ' |')
    for other in ('full', 'apart'):
        if {other, 'spawn'} <= {row['mode'] for row in rows}:
            report_modes(engine, rows, other)


def report_modes(engine: str, rows: list[dict], other: str) -> None:
    print(f'\n{engine}: spawn - {other}, paired rounds')
    print('| Case | Children | Drawn | Build | ms | CPU | GPU wait |')
    print('|---|---|---|---|---|---|---|')
    for key in dict.fromkeys((row['case'], row['children'], row['drawn'], row['build']) for row in rows):
        modes = {mode: {(row['run'], row['round']): row for row in rows
            if (row['case'], row['children'], row['drawn'], row['build']) == key and row['mode'] == mode} for mode in (other, 'spawn')}
        both = [(modes['spawn'][at], modes[other][at]) for at in modes[other] if at in modes['spawn']]
        print(f'| {key[0]} | {key[1]} | {"yes" if key[2] else "no"} | {key[3]} | ' +
            ' | '.join(difference([value(spawn) - value(before) for spawn, before in both]) for value in VALUES.values()) + ' |')


def measure(args: argparse.Namespace) -> int:
    plan = planned(args)
    builds = [Build('new', ROOT, args.test_bin, args.fixtures, [], {'godot': args.godot_build, 'unity': args.unity_project,
        'unreal': args.unreal_project}, args.work, args.interpreter)]
    if args.base:
        builds.append(Build('base', args.base, args.base_test_bin, args.base_fixtures, args.base_packages,
            {'godot': args.base_godot_build, 'unity': args.base_unity_project, 'unreal': args.base_unreal_project}, args.work, args.base_interpreter))
    engines = [engine for engine in args.engines if all(build.places[engine] for build in builds)]
    if not engines:
        raise SystemExit('No engine to run: give its options, with --base for both builds.')
    cases = {}  # every file is there before the first engine starts
    for build in builds:
        build.write()
        cases[build.name] = [(name, build.file(name, file), children) for name, file, children in plan]
    environment = dict(os.environ, LIBERAFX_GPU_LIVE_MODES=','.join(args.modes), LIBERAFX_GPU_LIVE_WARMUP=str(args.warmup),
        LIBERAFX_GPU_LIVE_DRAWN='1' if args.drawn else '0')
    rows, failed = [], False
    for run in range(args.runs):
        for engine in engines:
            for part, start in enumerate(range(0, len(plan), CASES_A_START)):
                for build in builds if run % 2 == 0 else reversed(builds):
                    chosen = cases[build.name][start:start + CASES_A_START]
                    names = {(file.stem, children): name for name, file, children in chosen}
                    output = args.work / f'{engine}-{build.name}-{run}-{part}'
                    output.mkdir(parents=True, exist_ok=True)
                    before = max((path.stat().st_mtime for path in output.rglob('*') if path.is_file()), default=0.0)
                    started = time.monotonic()
                    with open(output / 'runner.out', 'w', encoding='utf-8') as log:
                        code = subprocess.run(build.command(engine, args, output), cwd=build.checkout, stdout=log, stderr=subprocess.STDOUT,
                            env=dict(environment, LIBERAFX_GPU_LIVE_INTERPRETER=build.interpreter, LIBERAFX_GPU_LIVE_CASES=';'.join(f'{file.as_posix()}={children}'
                                for _, file, children in chosen))).returncode
                    found = read_rows(output, before)
                    wanted = len(chosen) * 5 * len(args.modes) * (2 if args.drawn and engine != 'godot' else 1)
                    print(f'{engine} {build.name} run {run + 1}: exit {code}, {len(found)} of {wanted} rounds, '
                        f'{time.monotonic() - started:.0f} s', flush=True)
                    if code != 0 or len(found) != wanted:
                        failed = True
                        print(f'  see {output}', flush=True)
                    for stem, children, mode, turn, ms, groups, cpu in found:
                        drawn = stem.endswith('-drawn')
                        rows.append({'engine': engine, 'build': build.name, 'run': run, 'case': names[(stem.removesuffix('-drawn'), int(children))],
                            'children': int(children), 'drawn': engine == 'godot' or drawn, 'mode': mode, 'round': int(turn),
                            'ms': float(ms), 'cpu': float(cpu), 'groups': float(groups)})
                    if rows:  # after every start: a run that is stopped keeps what it has
                        with open(args.work / 'gpu-live.csv', 'w', encoding='utf-8', newline='') as file:
                            writer = csv.DictWriter(file, fieldnames=list(rows[0]))
                            writer.writeheader()
                            writer.writerows(rows)
    for engine in engines:
        here = [row for row in rows if row['engine'] == engine]
        if here:
            report(engine, here, bool(args.base))
    return 1 if failed else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--test-bin', type=Path, required=True)
    parser.add_argument('--fixtures', type=Path, required=True)
    parser.add_argument('--engines', type=lambda text: listed(text, ENGINES), default=list(ENGINES))
    parser.add_argument('--godot-exe', default='')
    parser.add_argument('--unity-exe', default='')
    parser.add_argument('--godot-build', default='')
    parser.add_argument('--unity-project', default='')
    parser.add_argument('--unreal-project', default='')
    parser.add_argument('--plan', choices=('layout', 'live', 'all', 'model'))
    parser.add_argument('--cases', default='', help='slots:live percent:children[:curl|:curlarc],... of --gpu-live-timing-fixtures')
    parser.add_argument('--packages', type=packages, default=[], help='<name>=<file>.lfxp[:children],...')
    parser.add_argument('--modes', type=lambda text: listed(text, ('full', 'apart', 'spawn')), default=['spawn'])
    parser.add_argument('--drawn', action='store_true')
    parser.add_argument('--warmup', type=int, default=300, help='frames of 1/60 s before the first round, at least 150')
    parser.add_argument('--runs', type=int, default=4)
    parser.add_argument('--base', type=Path)
    parser.add_argument('--base-test-bin', type=Path)
    parser.add_argument('--base-fixtures', type=Path)
    parser.add_argument('--base-packages', type=packages, default=[], help='the base\'s own file of a case, by the case\'s name')
    parser.add_argument('--base-godot-build', default='')
    parser.add_argument('--base-unity-project', default='')
    parser.add_argument('--base-unreal-project', default='')
    parser.add_argument('--interpreter', type=Path)
    parser.add_argument('--base-interpreter', type=Path)
    parser.add_argument('--no-lock', action='store_true', help='a trial of the script; its ms mean nothing')
    args = parser.parse_args()
    if args.base and not (args.base_test_bin and args.base_fixtures):
        parser.error('--base needs --base-test-bin and --base-fixtures: packages made by its own converter.')
    for name in ('work', 'test_bin', 'fixtures', 'base', 'base_test_bin', 'base_fixtures', 'interpreter', 'base_interpreter'):
        if getattr(args, name):
            setattr(args, name, getattr(args, name).resolve())
    args.work.mkdir(parents=True, exist_ok=True)
    if args.no_lock or os.environ.get('LIBERAFX_GPU_LIVE_LOCKED') == '1':
        return measure(args)
    # Once more under the lock: the engine runners inside take their own locks as its children.
    return subprocess.run([sys.executable, str(ROOT / 'Tools/Invoke-WithEngineLock.py'), '--engine', 'measure', '--purpose',
        'GPU particle timing (#225)', '--', sys.executable, str(Path(__file__).resolve()), *sys.argv[1:]],
        env=dict(os.environ, LIBERAFX_GPU_LIVE_LOCKED='1')).returncode


if __name__ == '__main__':
    sys.exit(main())
