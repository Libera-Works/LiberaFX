"""What the timing scripts share: the benchmark programs of Runtime/benchmarks, and the numbers in what they print."""
import re
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

from . import engine_lock, engine_run, processes, quiet


def run(what: str, command: list, log: Path | None = None, variables: dict[str, str] | None = None) -> str:
    """Runs a program to its end and returns what it printed; with a log the errors stand there too."""
    process = engine_run.start([str(word) for word in command], stdout=subprocess.PIPE, stderr=subprocess.STDOUT if log else None,
                               env=engine_run.environment({'LIBERAFX_PREVIEW_LOOPBACK_ONLY': '1'}, variables or {}))
    text = process.communicate()[0].decode('utf-8', 'replace').replace('\r\n', '\n')
    if log:
        log.write_text(text, encoding='utf-8', newline='\n')
    if process.returncode:
        raise engine_run.RunError(f'{what} failed (exit {engine_run.signed(process.returncode)})' + (f'; see {log}.' if log else '.'))
    return text


def build_native(source: Path, build: Path, targets: list[str], logs: Path) -> dict[str, Path]:
    """The Release benchmark programs of a checkout by target name."""
    run('cmake configure', ['cmake', '-S', source / 'Runtime', '-B', build, '-DCMAKE_BUILD_TYPE=Release', '-DLIBERAFX_BUILD_BENCHMARKS=ON'], logs / 'cmake-configure.log')
    run('The native build', ['cmake', '--build', build, '--config', 'Release', '--target', *targets, '--parallel', '8'], logs / 'cmake-build.log')
    return {target: program(build, target) for target in targets}


def program(build: Path, target: str) -> Path:
    """Visual Studio and Xcode put it into a folder of the configuration."""
    name = processes.program_name(target)
    return next((path for path in (build / 'Release' / name, build / name) if path.is_file()), build / 'Release' / name)


def build_tests(source: Path, folder: Path, log: Path) -> Path:
    run('The build of the test program', ['dotnet', 'build', source / 'Tests/CommentImageSmokeTests.csproj', '-c', 'Release', '-o', folder], log)
    return folder / processes.program_name('CommentImageSmokeTests')


def number(text: str, name: str) -> str:
    """The value of name=value in a comment line, '' when the program does not print it."""
    found = re.search(rf'^#.*?\b{re.escape(name)}=([^,\s]+)', text, re.MULTILINE)
    return found[1] if found else ''


def row(text: str, name: str) -> list[str]:
    """The values behind name in the line 'name,value,value...'."""
    for line in text.splitlines():
        if line.startswith(f'{name},'):
            return line.split(',')[1:]
    raise engine_run.RunError(f"The benchmark printed no line '{name},...'.")


def host_run(benchmark: Path, package: Path, hosts: int, frames: int, mode: str, kept: Path) -> list[str]:
    """One run of liberafx_particle_host_benchmarks: mean and p95 of the simulation, the initial spawn (all ms) and the checksum.
    mode: auto (the batch plan where the package allows it) or interpreter."""
    text = run(f'{benchmark.name} {package.name}', [benchmark, package, hosts, frames, *(['--interpreter'] if mode == 'interpreter' else [])])
    kept.write_text(text, encoding='utf-8', newline='\n')
    simulation = row(text, 'simulation_all_instances')
    return [simulation[0], simulation[2], number(text, 'initial_spawn_all_ms'), number(text, 'checksum')]


class Table:
    """A .csv that is printed while it grows."""

    def __init__(self, *columns: str):
        self.lines = [','.join(columns)]

    def add(self, *values) -> None:
        self.lines.append(','.join(str(value) for value in values))
        print(self.lines[-1])

    def write(self, file: Path) -> None:
        file.write_text('\n'.join(self.lines) + '\n', encoding='utf-8', newline='\n')
        print(f'Wrote {file}')


def measure(work: Callable[[engine_lock.EngineLocks], int | None]) -> int:
    """The exit code of a timing command, which takes the lock 'measure' from the locks it is given: 75 when an engine outside every
    lock kept it from measuring, 76 when one ran beside the measurement, else what work returns, 1 for an error."""
    engine_run.open_output()
    locks = engine_lock.EngineLocks()
    try:
        return work(locks) or (quiet.DISTURBED if locks.disturbed else 0)
    except engine_lock.NotQuiet as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return quiet.NOT_STARTED
    except (engine_run.RunError, engine_lock.LockTimeout, OSError) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1


def whole_numbers(text: str) -> list[int]:
    """For argparse: 1,8,32."""
    return [int(word) for word in text.split(',')]
