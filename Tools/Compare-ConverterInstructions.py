"""Compares the instructions that two converters make of each node, in any order: proof I of docs/design/nodes-out-of-the-body.md, section 7.

    python Tools/Compare-ConverterInstructions.py <converter before> <converter after> [<effect or folder> ...] [--engine <id> ...]

It is for a change that may put the instructions in another order and nothing else, such as a node whose content moves from the code into its file.
Two programs are the same when each instruction of one stands in the other as often: the operation, the type, the settings, its node, and what it reads. What it reads
is not a number of a line but the whole calculation behind it, down to the constants and the reads. Where several nodes calculate the same value once, the nodes are
compared together, as the order decides which of them stands first.

A converter is its program or the folder with it. Without an effect it takes the bundled samples and the fixtures of Tests/Fixtures/Nodes, which have the cards that no
sample has. It reads the text of "LiberaFxConverter inspect --pyxis". That text does not have the keys of a curve, the cases of a choice, the way of a Signal and the tables of
a package, so equal bytes of the other effects (Compare-ConverterPackages.py) and the tests of values stay part of the proof.
Exit code 0: nothing differs. An effect that neither converter can read alone is named, as it is not compared."""
import argparse
import collections
import concurrent.futures
import hashlib
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT = ("Editor/Assets/Samples", "Tests/Fixtures/Nodes")
HEAD = re.compile(r"^(\S.*): \d+ instructions$")
RESULT = re.compile(r"^(v\d+) = ")
PART = r"v\d+(?:\.\w+|\[\d+\])*"
READS = re.compile(rf"(?:^| )({PART}(?:, {PART})*)$")

Instruction = collections.namedtuple("Instruction", "does nodes reads near whole")


def parse(text):
    """The programs of a text, as (name, instructions). `near` tells an instruction by what it reads directly, `whole` by all that is behind it."""
    programs, values = [], {}
    for line in text.splitlines():
        if head := HEAD.match(line):
            programs.append((head[1], []))
            values = {}
            continue
        if not line.strip():
            continue
        if not programs or not line.startswith("  "):
            raise ValueError(f"not a line of Pyxis: {line!r}")
        if line.startswith("  # "):
            continue  # what the program uses; its instructions say it too
        work, mark, owner = line[2:].partition(" ; ")
        if not mark:
            raise ValueError(f"an instruction without its node: {line!r}")
        work = work.rstrip()
        name = None
        if result := RESULT.match(work):
            name, work = result[1], work[result.end():]
        reads = []
        if operands := READS.search(work):
            work = work[:operands.start()]
            for operand in operands[1].split(", "):
                value = re.match(r"v\d+", operand)[0]
                if value not in values:
                    raise ValueError(f"reads a value that no line gives: {line!r}")
                reads.append((values[value], operand[len(value):]))
        first, _, also = owner.partition(", also ")
        nodes = tuple(sorted({first, *(also.split(", ") if also else [])}))
        near = (work, nodes, tuple(f"{value.does}{part} of {' = '.join(value.nodes)}" for value, part in reads))
        whole = hashlib.sha256(repr((work, nodes, [(value.whole, part) for value, part in reads])).encode()).hexdigest()
        item = Instruction(work, nodes, reads, near, whole)
        if name:
            values[name] = item
        programs[-1][1].append(item)
    return programs


def lines_of(items, sign):
    count = collections.Counter(item.near for item in items)
    return [f"{sign} {does} <- [{'; '.join(reads)}]  ; {' = '.join(nodes)}" + (f"  ({times} times)" if times > 1 else "") for (does, nodes, reads), times in count.items()]


def missing(items, others):
    """The instructions that the others do not have as often."""
    left = collections.Counter(item.whole for item in others)
    found = []
    for item in items:
        if left[item.whole] > 0:
            left[item.whole] -= 1
        else:
            found.append(item)
    return found


def differences(before, after):
    """What differs between two programs: a line for each instruction that is not there as often on the other side."""
    gone, new = missing(before, after), missing(after, before)
    if not gone and not new:
        return []
    # An instruction behind a changed one differs as a whole, but not in what it says itself. Only the first ones are of use to a reader.
    own = collections.Counter(item.near for item in gone)
    same = own & collections.Counter(item.near for item in new)

    def first(items):
        left, kept = collections.Counter(same), []
        for item in items:
            if left[item.near] > 0:
                left[item.near] -= 1
            else:
                kept.append(item)
        return kept
    lines = lines_of(first(gone), "-") + lines_of(first(new), "+")
    behind = sum(same.values())
    if behind:
        lines.append(f"{behind} more instruction(s) say the same and read a changed value")
    return lines


def compare(before, after):
    """What differs between two texts, as lines; empty when nothing does."""
    sides = []
    for text in (before, after):
        programs = collections.defaultdict(list)
        for name, items in parse(text):
            programs[name].append(items)
        sides.append(programs)
    lines = []
    for name in sorted(sides[0].keys() | sides[1].keys()):
        old, new = list(sides[0].get(name, [])), list(sides[1].get(name, []))
        # Several programs of one name: the equal ones first, then the others in their order.
        for items in list(old):
            equal = next((other for other in new if not missing(items, other) and not missing(other, items)), None)
            if equal is not None:
                old.remove(items)
                new.remove(equal)
        for items, other in zip(old, new):
            lines += [name] + ["  " + line for line in differences(items, other)]
        for side, sign in ((old[len(new):], "only before"), (new[len(old):], "only after")):
            lines += [f"{name}: {sign}, {len(items)} instructions" for items in side]
    return lines


def program(path):
    if not os.path.isdir(path):
        return path
    return os.path.join(path, "LiberaFxConverter.exe" if os.name == "nt" else "LiberaFxConverter")


def inspect(converter, effect, engine):
    """The text, or None and the message of the converter."""
    options = ["--engine", engine] if engine else []
    result = subprocess.run([program(converter), "inspect", effect, "--pyxis", *options], capture_output=True, text=True, encoding="utf-8", errors="replace")
    return (result.stdout, "") if result.returncode == 0 else (None, result.stderr.strip())


def effects(paths):
    for path in paths:
        if os.path.isdir(path):
            yield from sorted(os.path.join(at, name) for at, _, names in os.walk(path) for name in names if name.endswith(".lfxproj"))
        else:
            yield path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("before")
    parser.add_argument("after")
    parser.add_argument("effects", nargs="*")
    parser.add_argument("--engine", action="append", help="the first one of each effect, when none is named")
    parser.add_argument("--jobs", type=int, default=4)
    arguments = parser.parse_args()
    files = list(effects(arguments.effects or [os.path.join(ROOT, path) for path in DEFAULT]))
    work = [(file, engine) for file in files for engine in arguments.engine or [None]]
    compared = instructions = 0
    different, unread = [], []
    with concurrent.futures.ThreadPoolExecutor(max(1, arguments.jobs)) as pool:
        def both(item):
            return [inspect(converter, *item) for converter in (arguments.before, arguments.after)]
        for (file, engine), ((before, old_error), (after, new_error)) in zip(work, pool.map(both, work)):
            name = os.path.relpath(file, ROOT) if os.path.abspath(file).startswith(ROOT) else file
            name += f" ({engine})" if engine else ""
            if before is None and after is None:
                unread.append(f"{name}: {old_error.splitlines()[0] if old_error else 'no message'}")
                continue
            if before is None or after is None:
                different.append([f"{name}: only the converter {'after' if before is None else 'before'} reads it: {old_error or new_error}"])
                continue
            compared += 1
            instructions += sum(len(items) for _, items in parse(before))
            if lines := compare(before, after):
                different.append([name] + ["  " + line for line in lines])
    for lines in different:
        print("\n".join(lines))
    for line in unread:
        print(f"not compared, as neither converter reads it alone: {line}")
    print(f"{compared} effects compared, {instructions} instructions before; {len(different)} differ, {len(unread)} not compared")
    return 0 if compared and not different else 1


if __name__ == "__main__":
    sys.exit(main())
