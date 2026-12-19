"""#306: plays 16 effects of one package in two views in a new Unreal editor each time, and counts the runs that failed.

Before the fix, runs with CpuGlowTrails (the copies of a sprite draw for two views share one bounds readback) stopped
with "Assertion failed: IsCompleted()" or "The fence for the current GPU node has already been issued". One repeat alone
hardly ever crashed, so each run plays the package six times. Not part of the automatic runs. It counts crashes, not ms,
so each run takes the Unreal lock and not the measuring lock.

  python Tools/Stress-UnrealReadbacks.py --project <own .uproject> --package <fixtures>/samples/CpuGlowTrails.lfxp --output <folder>
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

RUNNER = Path(__file__).resolve().parent.parent / ".agents/skills/liberafx-local-test-suites/scripts/run-ue-tests.ps1"
CRASH = re.compile(r"appError called: [^\[]*|Unhandled Exception: .*")


def crash_line(log: Path) -> str:
    with log.open(encoding="utf-8-sig", errors="replace") as lines:
        for line in lines:
            if match := CRASH.search(line):
                return match.group().strip()
    return ""


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--runs", type=int, default=20)
    parser.add_argument("--views", type=int, choices=(1, 2), default=2)
    parser.add_argument("--repeats", type=int, default=6)
    parser.add_argument("--extra", default="", help="more arguments for the editor, as one string")
    options = parser.parse_args()
    if options.runs < 1 or options.repeats < 1:
        parser.error("--runs and --repeats are at least 1")
    package = options.package.resolve()
    for file in (package, options.project):
        if not file.is_file():
            parser.error(f"no such file: {file}")

    failed = 0
    for run in range(1, options.runs + 1):
        folder = options.output.resolve() / str(run)
        folder.mkdir(parents=True, exist_ok=True)
        log = folder / "ue.log"
        log.unlink(missing_ok=True)  # an old log must not stand in for an editor that did not start
        # The leading space keeps pwsh from reading "-Name=..." as a parameter of the runner.
        extra = (f' -LiberaPerViewPackage="{package}" -LiberaPerViewViews={options.views}'
                 f" -LiberaPerViewRepeats={options.repeats} {options.extra}").rstrip()
        with (folder / "run.txt").open("wb") as text:
            # Its own process: the lock is released after each run.
            code = subprocess.run(
                ["pwsh", "-NoProfile", "-File", str(RUNNER), "-Project", str(options.project.resolve()),
                 "-Fixtures", str(package.parent), "-Output", str(folder),
                 "-Filter", "Libera.Runtime.Benchmark.PerView", "-NotTiming", "-Extra", extra],
                stdout=text, stderr=subprocess.STDOUT).returncode
        if not log.is_file():
            sys.exit(f"run {run}: the editor did not start, see {folder / 'run.txt'}")
        failed += code != 0
        print(f"run {run}: exit {code} {crash_line(log) if code else ''}".rstrip(), flush=True)
    print(f"{failed} of {options.runs} runs failed")
    return int(failed > 0)


if __name__ == "__main__":
    sys.exit(main())
