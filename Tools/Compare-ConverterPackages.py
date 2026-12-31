"""Compares the packages that two converters make of every bundled sample and every past asset, byte for byte: a change that
is not meant to change a package shows here that it does not.

    python Tools/Compare-ConverterPackages.py <converter before> <converter after> --work <new folder>

A converter is its program or the folder with it (dotnet build Converter/Cli -c Release -o <folder>). The bundled samples are
converted in the project of Tests/Fixtures/Samples, which has the shared Point Set names that two of them read. The past
assets keep the groups that they were saved with (--embedded-groups): some have values of their own in a group with a newer
version, and only a person can take that update. Exit code 0: every effect was converted by both, and nothing differs."""
import argparse
import concurrent.futures
import filecmp
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SETS = {
    "samples": ("Editor/Assets/Samples", ["--project", os.path.join(ROOT, "Tests", "Fixtures", "Samples", "project.lfxsettings")]),
    "past": ("Tests/PastAssets", ["--embedded-groups"]),
}


def program(path):
    if not os.path.isdir(path):
        return path
    return os.path.join(path, "LiberaFxConverter.exe" if os.name == "nt" else "LiberaFxConverter")


def files(folder):
    return {os.path.relpath(os.path.join(at, name), folder) for at, _, names in os.walk(folder) for name in names}


def convert(converter, source, output, options):
    """The exit code, and the lines that are no "project -> package"."""
    result = subprocess.run([program(converter), "batch", source, output, *options], capture_output=True, text=True,
                            encoding="utf-8", errors="replace")
    lines = (result.stdout + result.stderr).splitlines()
    return result.returncode, [line for line in lines if line.strip() and " -> " not in line]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("--work", required=True, help="a new folder for the packages")
    arguments = parser.parse_args()
    if os.path.isdir(arguments.work) and os.listdir(arguments.work):
        parser.error(f"{arguments.work} is not empty")
    good = True
    for name, (source, options) in SETS.items():
        folders = {side: os.path.join(os.path.abspath(arguments.work), name, side) for side in ("before", "after")}
        for folder in folders.values():
            os.makedirs(folder)
        with concurrent.futures.ThreadPoolExecutor() as pool:
            runs = {side: pool.submit(convert, getattr(arguments, side), os.path.join(ROOT, source), folders[side], options) for side in folders}
        for side, run in runs.items():
            code, lines = run.result()
            if code != 0:
                good = False
                print(f"{name}: the converter {side} ended with {code}:")
            for line in lines:
                print(f"  {line}")
        before, after = files(folders["before"]), files(folders["after"])
        changed = sorted(path for path in before & after
                         if not filecmp.cmp(os.path.join(folders["before"], path), os.path.join(folders["after"], path), shallow=False))
        for title, paths in (("differs", changed), ("only before", sorted(before - after)), ("only after", sorted(after - before))):
            for path in paths:
                good = False
                print(f"  {title}: {path}")
        good = good and bool(before)
        print(f"{name}: {len(before)} packages before, {len(after)} after, {len(changed)} differ")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
