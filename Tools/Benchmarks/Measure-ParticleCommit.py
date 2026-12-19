"""Builds one commit's CPU particle benchmark and fixtures in a worktree of its own and times CpuFountain.

  python Tools/Benchmarks/Measure-ParticleCommit.py --commit 3caccaf6 --work-root G:/libera_agent_test_work_space/p144a

For regression checks across history (#144 stage 0). Each commit uses its own fixture writer (--particle-benchmark-fixtures) and
its own liberafx_particle_host_benchmarks, because package formats changed over time and old runtimes cannot read new fixtures.
The default command line of the harness (serial hosts, 30 warmup frames, dt 1/60, individual snapshot reads) has not changed
since 2026-11-21.

<work root>/src is the worktree (used again for the next commit), <work root>/<commit>/summary.csv has one row per run and the
raw outputs next to it. Takes the lock 'measure' before the timed part (#269).
Exit code 75: nothing measured, an engine ran outside every lock; 76: one ran beside the measurement, measure again."""
import argparse
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from liberatools import benchmarks, engine_lock, engine_run, files, paths, processes

HOST = 'liberafx_particle_host_benchmarks'


def git(folder: Path, *arguments: str) -> str:
    ended = subprocess.run(['git', '-C', str(folder), *arguments], capture_output=True, encoding='utf-8')
    if ended.returncode:
        raise engine_run.RunError(f"git {arguments[0]} failed: {ended.stderr.strip()}")
    return ended.stdout.strip()


def check_out(source: Path, commit: str) -> None:
    if not source.exists():
        git(paths.REPOSITORY, 'worktree', 'add', '--detach', str(source), commit)
    elif not (source / '.git').is_file():
        raise engine_run.RunError(f'{source} is not a worktree of this script.')
    else:
        git(source, 'checkout', '--detach', '--force', commit)
        git(source, 'clean', '-fdxq', '-e', 'build-bench')


def build(source: Path, out: Path) -> None:
    engine_run.new_folder(out)
    tests = benchmarks.build_tests(source, source / 'tests-bin', out / 'dotnet-build.log')
    benchmarks.run('The fixture writer', [tests, '--particle-benchmark-fixtures', out / 'fixtures'], out / 'fixtures.log', {'LIBERAFX_DATA_ROOT': str(out / 'data')})
    benchmarks.build_native(source, source / 'build-bench', [HOST], out)


def measure(options: argparse.Namespace, locks: engine_lock.EngineLocks) -> None:
    commit = git(paths.REPOSITORY, 'rev-parse', '--short=8', '--verify', f'{options.commit}^{{commit}}')
    source, out = options.work_root / 'src', options.work_root / commit
    options.work_root.mkdir(parents=True, exist_ok=True)
    check_out(source, commit)
    if not options.skip_build or not (out / 'fixtures').is_dir():
        build(source, out)
    program = benchmarks.program(source / 'build-bench', HOST)
    table = benchmarks.Table('commit', 'fixture', 'particles', 'hosts', 'mode', 'repeat', 'simulation_mean_ms', 'simulation_p95_ms', 'initial_spawn_ms', 'checksum')
    with locks.held('measure', f'Measure-ParticleCommit {commit} (CPU particle timings)'):
        for count in options.counts:
            for kind in options.kinds:
                package = next((file for suffix in ('.lfxp', '.lfxb') if (file := out / 'fixtures' / f'{kind}-{count}{suffix}').is_file()), None)
                for hosts in options.hosts if package else []:
                    for repeat in range(1, options.repeats + 1):
                        for mode in ('auto', 'interpreter'):   # in turn, so that slow drift of the machine hits both
                            kept = out / f'{kind}-{count}-h{hosts}-{mode}-r{repeat}.txt'
                            table.add(commit, kind, count, hosts, mode, repeat, *benchmarks.host_run(program, package, hosts, options.frames, mode, kept))
    if len(table.lines) == 1:
        raise engine_run.RunError(f"The fixtures of {commit} hold none of {', '.join(options.kinds)} with these counts.")
    table.write(out / 'summary.csv')


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--commit', required=True)
    parser.add_argument('--work-root', type=files.full_path, required=True)
    parser.add_argument('--counts', type=benchmarks.whole_numbers, default=[1000, 10000], help='particles, default: 1000,10000')
    parser.add_argument('--hosts', type=benchmarks.whole_numbers, default=[1, 8], help='default: 1,8')
    parser.add_argument('--kinds', type=engine_run.split_names, default=['CpuFountain'], help='fixtures without -<count>, default: CpuFountain')
    parser.add_argument('--frames', type=int, default=120)
    parser.add_argument('--repeats', type=int, default=3)
    parser.add_argument('--skip-build', action='store_true', help='take the build and the fixtures that are there')
    options = parser.parse_args()
    return benchmarks.measure(lambda locks: measure(options, locks))


if __name__ == '__main__':
    with processes.children_end_with_me():
        sys.exit(main())
