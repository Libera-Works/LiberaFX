"""Checks Tools/Compare-ConverterInstructions.py (#648) on the Pyxis texts of Tests/Fixtures/Pyxis: another order is no difference, and each planted change is
found: an operand, a lane, the order of two operands, an owner, a setting, an operation, a missing line, a line too many, a missing program. Run by docs-links."""
import contextlib
import glob
import importlib.util
import io
import os
import random
import re
import sys
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
TEXTS = os.path.join(os.path.dirname(HERE), "Tests", "Fixtures", "Pyxis")
spec = importlib.util.spec_from_file_location("instructions", os.path.join(HERE, "Compare-ConverterInstructions.py"))
tool = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tool)
VALUE = re.compile(r"\bv(\d+)\b")


def reads():
    """For Select-Tests: what this check reads."""
    return ["Tools/Compare-ConverterInstructions.py", "Tests/Fixtures/Pyxis/*.txt"]


def name_of(part):
    return part[0].rpartition(": ")[0]


def check(condition, message):
    if not condition:
        raise SystemExit(f"Test-CompareInstructions: {message}")


def programs(text):
    return [part.splitlines() for part in text.strip("\n").split("\n\n")]


def joined(parts):
    return "\n\n".join("\n".join(part) for part in parts) + "\n"


def operands(line):
    work = re.sub(r"^  v\d+ = ", "", line.partition(" ; ")[0]).rstrip()
    found = tool.READS.search(work)
    return found[1].split(", ") if found else []


def other_order(part, rng):
    """The same program in another order, with new numbers, and with another one of several equal nodes in front."""
    head, uses = part[0], [line for line in part[1:] if line.startswith("  # ")]
    waiting = [line for line in part[1:] if not line.startswith("  # ")]
    numbers, done = {}, []
    while waiting:
        ready = [line for line in waiting if all(VALUE.match(value)[1] in numbers for value in operands(line))]
        line = rng.choice(ready)
        waiting.remove(line)
        work, _, owner = line.partition(" ; ")
        given = re.match(r"  v(\d+) = ", work)
        own = operands(line)
        stem = work.rstrip()
        stem = stem[:len(stem) - len(", ".join(own))] if own else stem
        if given:
            numbers[given[1]] = str(len(numbers))
            stem = f"  v{numbers[given[1]]} = " + stem[given.end():]
        owners = owner.replace(", also ", ", ").split(", ")
        rng.shuffle(owners)
        done.append(stem + ", ".join(VALUE.sub(lambda found: "v" + numbers[found[1]], value) for value in own) + "  ; " + owners[0]
                    + (", also " + ", ".join(owners[1:]) if owners[1:] else ""))
    return [head, *uses, *done]


def planted(part, rng):
    """(what was changed, the program with it), each one alone."""
    lines = [index for index, line in enumerate(part) if index and not line.startswith("  # ")]

    def changed(index, line):
        return [*part[:index], *([line] if line is not None else []), *part[index + 1:]]

    def operand(line, old, new):
        work, mark, owner = line.partition(" ; ")
        text = work.rstrip()
        own = ", ".join(old)
        return text[:len(text) - len(own)] + ", ".join(new) + mark + owner
    constant = next((index for index in lines if re.match(r"  v\d+ = Constant Float ", part[index])), None)
    if constant:
        yield "a setting", changed(constant, re.sub(r"(Constant Float )\S+", r"\g<1>12345.5", part[constant], count=1))
    readers = [index for index in lines if operands(part[index])]
    if readers:
        index = rng.choice(readers)
        own = operands(part[index])
        at = rng.randrange(len(own))
        # A value that says something else than the one that is read.
        instructions = dict(zip(lines, tool.parse("\n".join(part))[0][1]))
        given = {int(VALUE.search(part[line])[1]): item for line, item in instructions.items() if line < index and re.match(r"  v\d+ = ", part[line])}
        was = given[int(VALUE.match(own[at])[1])]
        others = [number for number, item in given.items() if item.whole != was.whole]
        if others:
            yield "an operand", changed(index, operand(part[index], own, [*own[:at], f"v{rng.choice(others)}", *own[at + 1:]]))
        yield "a lane", changed(index, operand(part[index], own, [*own[:at], VALUE.match(own[at])[0] + "[9]", *own[at + 1:]]))
        yield "an operation", changed(index, re.sub(r"^(  (?:v\d+ = )?)\w+", r"\1Planted", part[index]))
    for index in readers:
        own = operands(part[index])
        if len(own) > 1 and own[0] != own[1]:
            first, second = (instructions[next(line for line in lines if part[line].startswith(f"  {VALUE.match(value)[0]} = "))] for value in own[:2])
            if first.whole != second.whole:
                yield "the order of two operands", changed(index, operand(part[index], own, [own[1], own[0], *own[2:]]))
                break
    index = rng.choice(lines)
    yield "an owner", changed(index, part[index].partition(" ; ")[0] + " ; (planted)")
    read = {VALUE.match(value)[1] for line in lines for value in operands(part[line])}
    last = next(index for index in reversed(lines) if not (found := re.match(r"  v(\d+) = ", part[index])) or found[1] not in read)
    yield "a missing line", changed(last, None)
    twice = re.sub(r"^  v\d+ = ", "  v99999 = ", part[last])
    yield "a line too many", [*part, twice]


def main():
    rng = random.Random(648)
    texts = sorted(glob.glob(os.path.join(TEXTS, "*.txt")))
    check(len(texts) > 5, "the texts of Tests/Fixtures/Pyxis are there")
    found = {}
    for path in texts:
        name = os.path.basename(path)
        with open(path, encoding="utf-8") as stream:
            text = stream.read()
        parts = programs(text)
        check(tool.compare(text, text) == [], f"{name} is equal to itself")
        mixed = joined(rng.sample([other_order(part, rng) for part in parts], len(parts)))
        check(mixed != text and tool.compare(text, mixed) == [], f"{name}: another order is no difference: {tool.compare(text, mixed)[:6]}")
        for place in rng.sample(range(len(parts)), min(len(parts), 4)):
            for what, part in planted(parts[place], rng):
                for other in (joined([*parts[:place], part, *parts[place + 1:]]), joined([*parts[:place], other_order(part, rng), *parts[place + 1:]])):
                    lines = tool.compare(text, other)
                    check(lines, f"{name}, {parts[place][0]}: {what} was not found")
                    named = [line for line in lines if not line.startswith("  ")]
                    check(named == [name_of(part)], f"{name}: {what} is in {name_of(part)}, and the tool names {named}")
                    found[what] = found.get(what, 0) + 1
        if len(parts) > 1:
            check(any("only before" in line for line in tool.compare(text, joined(parts[1:]))) or parts[0] in parts[1:], f"{name}: a missing program was not found")
    check(len(found) == 8 and min(found.values()) >= 4, f"each kind of change was planted: {found}")
    for bad in ("  v0 = Constant Float 1  ; a\n", "CPU a: 1 instructions\n  v0 = Move Float v7  ; a\n", "CPU a: 1 instructions\n  v0 = Constant Float 1\n"):
        try:
            tool.parse(bad)
        except ValueError:
            continue
        check(False, f"a text that is no Pyxis is refused: {bad!r}")

    # The program itself: exit codes, and what it cannot read is named.
    with open(texts[0], encoding="utf-8") as stream:
        text = stream.read()

    def run(answers):
        with mock.patch.object(tool, "inspect", lambda converter, effect, engine: answers[converter]), mock.patch.object(sys, "argv", ["tool", "old", "new", "one.lfxproj"]), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            return tool.main(), output.getvalue()
    check(run({"old": (text, ""), "new": (text, "")})[0] == 0, "equal: exit code 0")
    check(run({"old": (text, ""), "new": (joined(programs(text)[1:]), "")})[0] == 1, "different: exit code 1")
    code, output = run({"old": (text, ""), "new": (None, "broken")})
    check(code == 1 and "only the converter before reads it: broken" in output, "an effect that only one converter reads is a difference")
    code, output = run({"old": (None, "why"), "new": (None, "why")})
    check(code == 1 and "not compared" in output and "why" in output, "nothing compared is no success")
    print(f"PASS comparing instructions: {len(texts)} texts in another order; planted and found: " + ", ".join(f"{what} {count}" for what, count in sorted(found.items())))


if __name__ == "__main__":
    main()
