"""Measures the CPU particle VM paths for #144 (typed VM values), so that the same numbers can be taken before and after a change.

  python Tools/Measure-VmBaseline.py --output-directory <new folder>

Builds the test program and the native benchmarks in Release, writes fresh fixtures (--particle-benchmark-fixtures), then runs
liberafx_particle_host_benchmarks over:
  CpuFountain-<n>         reference compile (no kernel optimisation)
  CpuFountain-aot-<n>     distribution compile (the passes of the converter, "AOT")
  CpuFountain-move-<n>    the same Fountain with Particle Move instead of Integrate Motion (the 2026-11 graph shape)
  CpuMatrix-<n>           matrix-heavy Update (TRS build, multiply, inverse, two point transforms, decompose)
each automatic (the batch plan where the package allows it) and on the interpreter, and liberafx_math_backend_benchmarks once.
summary.csv has one row per run, the raw outputs stand next to it. See docs/design/vm-typed-values.md, "Baseline".

#151: then the Niagara Fountain template conditions (docs/design/cpu-particle-speed.md, stage 0: Spawn Rate 10000/s, lifetime
1.4-1.75 s, about 15,800 live particles; engine-fountain-template.lfxp) through liberafx_particle_phase_benchmarks: 600 warm-up
frames, then --template-frames at 1/60 s, on each lane count and once on the interpreter. template.csv has one row per run; the
Niagara side is measured in Unreal (Benchmark.LiberaComparison.Fountain.TemplateTiming).

Takes the lock 'measure' before the timed part: it waits until no other engine or build job runs (#269).
Exit code 75: nothing measured, an engine ran outside every lock; 76: one ran beside the measurement, measure again."""
import argparse
import sys
from pathlib import Path

from liberatools import benchmarks, engine_lock, engine_run, files, paths, processes

KINDS = ('CpuFountain', 'CpuFountain-aot', 'CpuFountain-move', 'CpuMatrix')
HOST, PHASE, MATH = 'liberafx_particle_host_benchmarks', 'liberafx_particle_phase_benchmarks', 'liberafx_math_backend_benchmarks'


def measure_hosts(program: Path, fixtures: Path, options: argparse.Namespace) -> None:
    out = options.output_directory
    table = benchmarks.Table('fixture', 'particles', 'hosts', 'mode', 'repeat', 'simulation_mean_ms', 'simulation_p95_ms', 'initial_spawn_ms', 'checksum',
                             'cpu_bytes_created', 'cpu_bytes_spawned')
    for count in options.counts:
        for kind in KINDS:
            package = fixtures / f'{kind}-{count}.lfxp'
            if not package.is_file():
                continue
            for hosts in options.hosts:
                for mode in ('auto', 'interpreter'):
                    for repeat in range(1, options.repeats + 1):
                        kept = out / f'{kind}-{count}-h{hosts}-{mode}-r{repeat}.txt'
                        values = benchmarks.host_run(program, package, hosts, options.frames, mode, kept)
                        text = kept.read_text(encoding='utf-8')
                        table.add(kind, count, hosts, mode, repeat, *values, *(benchmarks.number(text, f'cpu_bytes_per_host_{when}') for when in ('created', 'spawned')))
    table.write(out / 'summary.csv')


def measure_template(program: Path, package: Path, options: argparse.Namespace) -> None:
    table = benchmarks.Table('fixture', 'live_particles', 'mode', 'lanes', 'repeat', 'advance_ms_per_frame', 'allocations_per_frame')
    for lanes in [*options.lanes, None]:
        mode, words = ('interpreter', ['--interpreter']) if lanes is None else ('lanes', ['--lanes', lanes] if lanes else []) # without the option the program takes its own number
        for repeat in range(1, options.repeats + 1):
            text = benchmarks.run(f'{PHASE} {mode}', [program, package, 600, options.template_frames, *words])
            name = mode if lanes is None else f'lanes-{lanes}'
            (options.output_directory / f'template-{name}-r{repeat}.txt').write_text(text, encoding='utf-8', newline='\n')
            table.add('engine-fountain-template', benchmarks.number(text, 'live_particles'), mode, '' if lanes is None else lanes, repeat,
                      benchmarks.row(text, 'advance_wall')[0], benchmarks.number(text, 'allocations_per_frame'))
    table.write(options.output_directory / 'template.csv')


def measure(options: argparse.Namespace, locks: engine_lock.EngineLocks) -> None:
    out = options.output_directory
    if out.exists():
        raise engine_run.RunError(f'Use a new output directory: {out}')
    out.mkdir(parents=True)
    fixtures, data = out / 'fixtures', {'LIBERAFX_DATA_ROOT': str(out / 'data')}
    tests = benchmarks.build_tests(paths.REPOSITORY, out / 'tests-bin', out / 'dotnet-build.log')
    benchmarks.run('The fixture writer', [tests, '--particle-benchmark-fixtures', fixtures], out / 'fixtures.log', data)
    programs = benchmarks.build_native(paths.REPOSITORY, out / 'build', [HOST, PHASE, MATH], out)
    with locks.held('measure', 'Measure-VmBaseline (CPU particle VM timings)'):
        measure_hosts(programs[HOST], fixtures, options)
        measure_template(programs[PHASE], fixtures / 'comparison/engine-fountain-template.lfxp', options)
        # Typed program layout since #151 (the test fixture expands its compact description).
        (out / 'math-backend.csv').write_text(benchmarks.run(MATH, [programs[MATH]]), encoding='utf-8', newline='\n')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--output-directory', type=files.full_path, required=True, help='a new folder')
    parser.add_argument('--hosts', type=benchmarks.whole_numbers, default=[1, 8, 32], help='default: 1,8,32')
    parser.add_argument('--counts', type=benchmarks.whole_numbers, default=[1000, 10000], help='particles, default: 1000,10000')
    parser.add_argument('--frames', type=int, default=120)
    parser.add_argument('--repeats', type=int, default=3)
    parser.add_argument('--lanes', type=benchmarks.whole_numbers, default=[1, 2, 4, 8, 0], help='0 = automatic; default: 1,2,4,8,0')
    parser.add_argument('--template-frames', type=int, default=600)
    options = parser.parse_args()
    return benchmarks.measure(lambda locks: measure(options, locks))


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
