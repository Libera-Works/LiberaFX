"""Says where the time goes in the traces of libera.Comparison.Scaling (#394): one table per configuration, in ms per frame.

  python Tools/Benchmarks/summarize-unreal-scaling.py --output <the run's -LiberaComparisonOutput> [--engine <UE folder>] [--top 12]

The run writes the traces with -LiberaScalingTrace=<frames> (Tools/Benchmarks/Unreal/LiberaEngineComparison, LiberaScalingComparison.cpp).
Unreal Insights reads them without a window; its tables stay in <output>/trace/*.csv, so a second call does not read a trace again.

Writes <output>/unreal-scaling-where.csv and prints, for each configuration:
  - the parts (PARTS below): the existing scopes that belong to one step. A part counts a scope with everything inside it;
    the parts of one thread do not contain each other, but one may leave out time that no scope covers.
  - the timers with the most time of their own on the game thread, the render threads and the GPU, whoever made them: this is the
    only view of Niagara's column, and it shows what the parts miss.
Tracing costs time itself: take the numbers of unreal-scaling.csv for a comparison, and these for the shares."""
import argparse
import csv
import os
import re
import subprocess
import sys
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

ENGINE = Path(r'C:\Program Files\Epic Games\UE_5.9')
FRAME = 'FEngineLoop::Tick'

# An export's name and its threads. Insights puts the GPU's timers into every export, whatever the threads: "gpu" asks for no thread,
# and is taken off the others.
GROUPS = {'gpu': 'no-such-thread', 'game': 'GameThread', 'render': 'RenderThread*,RHIThread*', 'all': '*'}

# (thread, part, timer names)
PARTS = [
    ('game', 'effects queue their frame', ['Libera_SpawnableAdvance']),
    ('game', 'advance: the wait for it', ['LiberaSharedEffects_WaitAdvance']),
    ('all', 'advance: on its worker', ['LiberaSharedEffects_AsyncAdvance']),
    ('game', 'prepare: allocate the arrays', ['Libera_CpuSprite_Allocate']),
    ('game', 'prepare: read and pack, until all threads are done', ['Libera_ParallelFor']),
    ('all', 'read and pack of one draw', ['Libera_CpuSprite_ReadPack']),
    ('game', 'prepare: list the draws', ['Libera_Prepare_Collect']),
    ('game', 'complete the effects (all of the next nine)', ['Libera_CompleteEffect']),
    ('game', 'effect: its draws (all of the next five)', ['Libera_StageDraws']),
    ('game', 'effect: procedural update', ['Libera_Procedural_Update']),
    ('game', 'draw: write its material', ['Libera_CpuSprite_BindMaterial']),
    ('game', 'draw: Render View', ['Libera_CpuSprite_View']),
    ('game', 'commands: each draw', ['Libera_CpuSprite_Gpu']),
    ('game', 'draw: batch key (a part of its commands)', ['Libera_CpuSprite_BatchKey']),
    ('game', 'effect: events', ['Libera_Effect_Events']),
    ('game', 'effect: statistics', ['Libera_Effect_Statistics']),
    ('game', 'effect: broadcast', ['Libera_Effect_Broadcast']),
    ('game', 'commands: the shared draws', ['Libera_DrawBatches']),
    ('render', 'upload: material values', ['LiberaBatchParticleValues']),
    ('render', 'upload and dispatch: recording', ['LiberaGpu.CpuSprites']),
    ('gpu', 'compute: sprites (evaluate, sort, write)', ['LiberaGpu.CpuSprites']),
    ('gpu', 'draw: translucency', ['Translucency']),
]


@dataclass
class Timer:
    count: float = 0
    inclusive: float = 0
    exclusive: float = 0


@dataclass
class Trace:
    name: str
    frames: float = 0
    groups: dict[str, dict[str, Timer]] = field(default_factory=dict)


def export(insights: Path, trace: Path) -> dict[str, Path]:
    """Insights' timer tables of one trace, by group."""
    tables = {group: trace.with_name(f'{trace.stem}.{group}.csv') for group in GROUPS}
    if all(table.is_file() and table.stat().st_mtime >= trace.stat().st_mtime for table in tables.values()):
        return tables
    commands = trace.with_suffix('.rsp')
    commands.write_text(''.join(f'TimingInsights.ExportTimerStatistics "{tables[group].as_posix()}" -threads="{threads}"\n'
                                for group, threads in GROUPS.items()), encoding='utf-8')
    # One string: Insights reads the quotes itself and does not know the way a list is quoted.
    line = (f'"{insights}" -OpenTraceFile="{trace}" -ABSLOG="{trace.with_suffix(".insights.log")}" -AutoQuit -NoUI '
            f'-ExecOnAnalysisCompleteCmd="@={commands}" -log')
    subprocess.run(line, check=False, timeout=1200, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    missing = [table.name for table in tables.values() if not table.is_file()]
    if missing:
        sys.exit(f'Insights wrote no {", ".join(missing)}; see {trace.with_suffix(".insights.log")}')
    return tables


def column(row: dict[str, str], *names: str) -> str:
    """The value of a column, whose name differs between the engine versions (Incl, Inclusive, Inc.Time...)."""
    for key, value in row.items():
        plain = re.sub(r'[^a-z]', '', (key or '').lower())
        if plain in names:
            return value
    sys.exit(f'Insights\' table has none of the columns {names}: {list(row)}')


def read(table: Path) -> dict[str, Timer]:
    timers: dict[str, Timer] = defaultdict(Timer)
    with table.open(encoding='utf-8-sig', newline='') as file:
        for row in csv.DictReader(file):
            timer = timers[column(row, 'name', 'timername')]
            timer.count += float(column(row, 'count', 'instancecount'))
            timer.inclusive += float(column(row, 'incl', 'inclusive', 'inctime', 'totalinclusivetime'))
            timer.exclusive += float(column(row, 'excl', 'exclusive', 'exctime', 'totalexclusivetime'))
    return timers


def without(timers: dict[str, Timer], others: dict[str, Timer]) -> dict[str, Timer]:
    left = {}
    for name, timer in timers.items():
        other = others.get(name, Timer())
        if timer.count - other.count > 0.5:
            left[name] = Timer(timer.count - other.count, max(0.0, timer.inclusive - other.inclusive),
                               max(0.0, timer.exclusive - other.exclusive))
    return left


def load(insights: Path, path: Path) -> Trace:
    tables = {group: read(table) for group, table in export(insights, path).items()}
    trace = Trace(path.stem)
    trace.groups = {group: timers if group == 'gpu' else without(timers, tables['gpu']) for group, timers in tables.items()}
    trace.frames = trace.groups['game'].get(FRAME, Timer()).count
    if trace.frames < 1:
        sys.exit(f'{path.name} has no "{FRAME}" on the game thread')
    return trace


def matches(timer: str, name: str) -> bool:
    """A scope's name, also where the engine appends a value ("LiberaGpu.CpuSprites 3") or puts it in a list."""
    return timer == name or re.match(re.escape(name) + r'\b(?![._])', timer) is not None


def rows(trace: Trace, top: int) -> list[tuple[str, str, str, float, float]]:
    """(thread, kind, name, ms per frame, calls per frame)"""
    result = []
    for group, part, names in PARTS:
        found = [timer for name, timer in trace.groups[group].items() if any(matches(name, wanted) for wanted in names)]
        if found:
            result.append((group, 'part', part, sum(timer.inclusive for timer in found) * 1000 / trace.frames,
                           sum(timer.count for timer in found) / trace.frames))
    for group in ('game', 'render', 'gpu'):
        own = sorted(trace.groups[group].items(), key=lambda item: -item[1].exclusive)[:top]
        result += [(group, 'own time', name, timer.exclusive * 1000 / trace.frames, timer.count / trace.frames) for name, timer in own]
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--engine', type=Path, default=Path(os.environ.get('UE_ROOT', ENGINE)))
    parser.add_argument('--top', type=int, default=12)
    options = parser.parse_args()
    insights = options.engine / 'Engine/Binaries/Win64/UnrealInsights.exe'
    traces = sorted((options.output.resolve() / 'trace').glob('*.utrace'))
    if not insights.is_file() or not traces:
        sys.exit(f'No {insights}' if traces else f'No traces in {options.output / "trace"}: run with -LiberaScalingTrace=<frames>')
    written = options.output / 'unreal-scaling-where.csv'
    with written.open('w', encoding='utf-8', newline='') as file:
        writer = csv.writer(file)
        writer.writerow(['configuration', 'thread', 'kind', 'name', 'ms_per_frame', 'calls_per_frame'])
        for path in traces:
            trace = load(insights, path)
            print(f'\n{trace.name} ({trace.frames:.0f} frames)')
            for thread, kind, name, milliseconds, calls in rows(trace, options.top):
                writer.writerow([trace.name, thread, kind, name, f'{milliseconds:.4f}', f'{calls:.2f}'])
                print(f'  {thread:<7}{kind:<9}{milliseconds:9.3f} ms {calls:9.1f} x  {name}')
    print(f'\nWritten to {written}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
