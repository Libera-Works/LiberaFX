"""#294: writes the full name of every GPU operator in saved projects ("Add" -> "libera.nodes.gpu/Add").

    python Tools/Convert-GpuOperatorNames.py [--dry-run] <file or folder> ...

A folder is searched for .lfxproj and .lfxgroup files (not through links). Only the "op" values of GPU graph nodes
(kernels[].nodes[].op) change; every other byte, the line endings and a byte order mark stay. All files are checked
before one is written: an operator this version does not know, or a file that is not JSON, stops the run. Running it
again changes nothing. Keep a copy of the projects, as with any conversion.
"""
import argparse
import collections
import json
import os
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PACK = "libera.nodes.gpu"
EXTENSIONS = {".lfxproj", ".lfxgroup"}
BOM = b"\xef\xbb\xbf"
TOKEN = re.compile(rb'[ \t\r\n]*(?:("(?:[^"\\]|\\.)*")|([{}\[\],:])|([^\s{}\[\],:"]+))', re.S)


class Refused(Exception):
    pass


def known_operators():
    """The GpuOp names of Converter/Gpu/Model.cs."""
    text = (ROOT / "Converter/Gpu/Model.cs").read_text(encoding="utf-8")
    body = re.search(r"public enum GpuOp\s*\{(.*?)\n\}", text, re.S).group(1)
    names = set(re.findall(r"\b([A-Za-z]\w*)\s*=\s*\d+", re.sub(r"//[^\n]*", "", body)))
    if len(names) < 50:
        raise SystemExit("cannot read the operator names from Converter/Gpu/Model.cs")
    return names


def is_operator(path):
    return len(path) >= 5 and path[-1] == "op" and isinstance(path[-2], int) and path[-3] == "nodes" and \
        isinstance(path[-4], int) and path[-5] == "kernels"


def convert(data, names):
    """The new bytes and a Counter of (old, new) names."""
    start = len(BOM) if data.startswith(BOM) else 0
    try:
        json.loads(data[start:].decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError, RecursionError) as problem:
        raise Refused(f"not a JSON file: {problem}")
    path, containers, key_next = [], [], False
    out, copied, changes = [], 0, collections.Counter()
    at = start
    while match := TOKEN.match(data, at):
        at = match.end()
        text, mark, _ = match.groups()
        if mark in (b"{", b"["):
            containers.append(mark)
            path.append(0 if mark == b"[" else None)
            key_next = mark == b"{"
        elif mark in (b"}", b"]"):
            containers.pop()
            path.pop()
            key_next = False
        elif mark == b",":
            if containers[-1] == b"[":
                path[-1] += 1
            key_next = containers[-1] == b"{"
        elif mark == b":":
            key_next = False
        elif text is not None:
            value = json.loads(text.decode("utf-8"), strict=False)
            if key_next:
                path[-1] = value
            elif is_operator(path):
                prefix, slash, name = value.rpartition("/")
                if name not in names or (slash and prefix != PACK):
                    raise Refused(f"{'.'.join(map(str, path))}: unknown GPU operator '{value}'")
                if not slash:
                    out += [data[copied:match.start(1)], f'"{PACK}/{name}"'.encode()]
                    copied = match.end(1)
                    changes[(value, f"{PACK}/{name}")] += 1
            elif '"kernels"' in value and '"op"' in value:
                raise Refused(f"{'.'.join(map(str, path))}: a GPU graph inside a text value is not converted")
    return b"".join(out + [data[copied:]]), changes


def files(arguments):
    for argument in map(pathlib.Path, arguments):
        if argument.is_file():
            yield argument
        elif argument.is_dir():
            for folder, children, entries in os.walk(argument, followlinks=False):
                children[:] = sorted(c for c in children if not os.path.islink(os.path.join(folder, c)) and
                                     not getattr(os.path, "isjunction", lambda _: False)(os.path.join(folder, c)))
                yield from (pathlib.Path(folder, entry) for entry in sorted(entries)
                            if pathlib.Path(entry).suffix.lower() in EXTENSIONS)
        else:
            raise SystemExit(f"{argument}: no such file or folder")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="+")
    parser.add_argument("--dry-run", action="store_true", help="list what would change and write nothing")
    options = parser.parse_args()
    names, results, refused, total = known_operators(), [], 0, 0
    for file in files(options.paths):
        total += 1
        try:
            data = file.read_bytes()
            result, changes = convert(data, names)
            if changes:
                results.append((file, result, changes))
        except Refused as problem:
            refused += 1
            print(f"{file}: {problem}", file=sys.stderr)
    for file, _, changes in results:
        print(f"{file}: {sum(changes.values())} operators")
        if options.dry_run:
            for (old, new), count in sorted(changes.items()):
                print(f"    {old} -> {new} ({count})")
    if refused:
        print(f"{refused} of {total} files refused; nothing was written.", file=sys.stderr)
        return 1
    if not options.dry_run:
        for file, result, _ in results:
            temporary = file.with_name(file.name + ".converting")
            with open(temporary, "xb") as stream:
                stream.write(result)
            os.replace(temporary, file)
    print(f"{len(results)} of {total} files {'would change' if options.dry_run else 'changed'}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
