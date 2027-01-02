"""Checks Tools/Compare-ConverterInstructions.py (#648) on the Pyxis texts of Tests/Fixtures/Pyxis: another order is no difference, and each planted change is
found: an operand, a lane, the order of two operands, an owner, a setting, an operation, a missing line, a line too many, a missing program. Then a card whose content
moved: each difference needs its allowance, and with all of them a planted fault is still red. Run by docs-links."""
import contextlib
import glob
import hashlib
import importlib.util
import io
import json
import os
import random
import re
import shutil
import sys
import tempfile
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
        others = [number for number, item in given.items() if item.value != was.value]
        if others:
            yield "an operand", changed(index, operand(part[index], own, [*own[:at], f"v{rng.choice(others)}", *own[at + 1:]]))
        yield "a lane", changed(index, operand(part[index], own, [*own[:at], VALUE.match(own[at])[0] + "[9]", *own[at + 1:]]))
        yield "an operation", changed(index, re.sub(r"^(  (?:v\d+ = )?)\w+", r"\1Planted", part[index]))
    for index in readers:
        own = operands(part[index])
        if len(own) > 1 and own[0] != own[1]:
            first, second = (instructions[next(line for line in lines if part[line].startswith(f"  {VALUE.match(value)[0]} = "))] for value in own[:2])
            if first.value != second.value:
                yield "the order of two operands", changed(index, operand(part[index], own, [own[1], own[0], *own[2:]]))
                break
    index = rng.choice(lines)
    yield "an owner", changed(index, part[index].partition(" ; ")[0] + " ; (planted)")
    read = {VALUE.match(value)[1] for line in lines for value in operands(part[line])}
    last = next(index for index in reversed(lines) if not (found := re.match(r"  v(\d+) = ", part[index])) or found[1] not in read)
    yield "a missing line", changed(last, None)
    twice = re.sub(r"^  v\d+ = ", "  v99999 = ", part[last])
    yield "a line too many", [*part, twice]


CARD, ASSET = "11111111-2222-4333-8444-555555555555", "99999999-2222-4333-8444-555555555555"
NODE = "Tests.Move"
EFFECT = {"assetId": ASSET, "graphs": {"main": {
    "code": ["card = move.card(a: age)", "`its friend` = age + 1", "age = instanceAge()", "out = transform(position: card)"],
    "ids": {"card": CARD, "its friend": "22222222-2222-4333-8444-555555555555", "out": "33333333-2222-4333-8444-555555555555"}}}}


def made(role):
    return "(" + hashlib.sha256(f"{NODE}.v1:{CARD}:{role}".encode()).hexdigest()[:8] + ")"


# A card that code made, and the same one from its content: a number in the box of its line, one that is calculated ahead, a line that nobody reads, a Multiply that is
# a Divide now, and a value that the friend has alone now.
BEFORE = f"""CPU main: 14 instructions
  v0 = ReadUniform Float InstanceAge  ; age
  v1 = Parameter Float 2  ; {made("low")}
  v2 = Move Float v1  ; {made("low")}
  v3 = Subtract Float v0, v2  ; {made("above")}
  v4 = Constant Float 5  ; {made("part")}
  v5 = Multiply Float v3, v4  ; {made("part")}
  v6 = Length Float v0  ; {made("unread")}
  v7 = Constant Float 1  ; its friend, also {made("step")}
  v8 = Add Float v0, v7  ; its friend, also {made("step")}
  v9 = Subtract Float v5, v0  ; card
  v10 = Add Float v9, v6  ; {made("nobody")}
  v11 = Broadcast Float3 v9  ; (abcdef01)
  WriteMatrix v11, v8  ; out
  WriteSize v9, v3  ; out
"""
AFTER = """CPU main: 11 instructions
  v0 = Constant Float 2  ; card/above
  v1 = ReadUniform Float InstanceAge  ; age
  v2 = Constant Float 6  ; card/part
  v3 = Constant Float 1  ; card/part, also its friend
  v4 = Subtract Float v2, v3  ; card/part
  v5 = Subtract Float v1, v0  ; card/above
  v6 = Divide Float v5, v4  ; card/part
  v7 = Add Float v1, v3  ; its friend
  v8 = Subtract Float v6, v1  ; card
  v9 = Broadcast Float3 v8  ; (abcdef01)
  WriteMatrix v9, v7  ; out
  WriteSize v8, v5  ; out
"""
MEANT = ["move.card: numbers: in the box", "card: ahead: the width", "ca*: unread: nobody reads it", "card: shared: only the friend has it", "card: becomes Multiply Float -> Divide Float: a trial"]
FAULTS = {
    "an operand of another card": ("v8 = Subtract Float v6, v1 ", "v8 = Subtract Float v6, v7 "),
    "an operand of the same card": ("WriteSize v8, v5", "WriteSize v8, v6"),
    "a value inside another card's line": ("WriteSize v8, v5", "WriteSize v8, v4"),
    "a changed number": ("v0 = Constant Float 2 ", "v0 = Constant Float 2.5 "),
    "a changed number that is calculated ahead": ("v2 = Constant Float 6 ", "v2 = Constant Float 7 "),
    "two operands in the other order": ("v5 = Subtract Float v1, v0", "v5 = Subtract Float v0, v1"),
    "two fixed operands in the other order": ("v4 = Subtract Float v2, v3", "v4 = Subtract Float v3, v2"),
    "a missing instruction": ("  v9 = Broadcast Float3 v8  ; (abcdef01)\n  WriteMatrix v9,", "  WriteMatrix v8,"),
    "a missing instruction that writes": ("  WriteSize v8, v5  ; out\n", ""),
    "a wrong owner": ("v5 = Subtract Float v1, v0  ; card/above", "v5 = Subtract Float v1, v0  ; its friend"),
    "an instruction of two cards": ("v6 = Divide Float v5, v4  ; card/part", "v6 = Divide Float v5, v4  ; card/part, also its friend"),
    "a changed result that is a fixed number": ("v6 = Divide Float v5, v4 ", "v6 = Divide Float v0, v4 "),
    "another operation": ("v8 = Subtract Float v6, v1", "v8 = Add Float v6, v1"),
    "another lane": ("WriteMatrix v9, v7", "WriteMatrix v9[1], v7"),
}


def moved():
    """A card whose content moved into its file."""
    cards = tool.Cards(EFFECT, {NODE: ["above", "low", "nobody", "part", "step", "unread"]})

    def red(after, allowed):
        rules = [tool.Allowance(text) for text in allowed]
        answers = {}
        return tool.compare(BEFORE, after, cards, rules, answers), rules, answers
    lines, rules, answers = red(AFTER, MEANT)
    check(not lines and all(rule.used for rule in rules), f"what is meant is allowed: {lines}, {[(rule.text, rule.used) for rule in rules]}")
    check(answers["allowed"] == 1 and answers["same"] == 4, f"one card is allowed and the others are the same: {answers}")
    for index, text in enumerate(MEANT):
        lines, _, _ = red(AFTER, MEANT[:index] + MEANT[index + 1:])
        check(lines[:2] == ["CPU main", "  card"], f"without '{text}' the card is red, and only it: {lines}")
    check(red(AFTER, [text.replace("ca*", "other").replace("move.card", "other").replace("card:", "other:") for text in MEANT])[0], "an allowance for another card does not help")
    for what, (old, new) in FAULTS.items():
        check(AFTER.count(old) == 1, f"the place of '{what}'")
        check(red(AFTER.replace(old, new), MEANT)[0], f"with all allowances, {what} was not found")
    # Without names, as in the kernels of GPU particles: the calculations of the whole program.
    bare = [re.sub(r"; .*", "; (update00001)", text) for text in (BEFORE, AFTER)]
    meant = [text.replace(text.split(":")[0] + ":", "(numbered):", 1) for text in MEANT if "shared" not in text]
    for what, (old, new) in {"nothing": ("", ""), **FAULTS}.items():
        other = re.sub(r"; .*", "; (update00001)", AFTER.replace(old, new) if old else AFTER)
        lines = tool.compare(bare[0], other, cards, [tool.Allowance(text) for text in meant])
        check(bool(lines) == (what not in ("nothing", "a wrong owner", "an instruction of two cards")), f"without names, {what}: {lines}")
    for bad in ("card: numbers", "card: everything: why", "card: becomes Add Float: why", "card: new: why", "card: shared Add: why"):
        try:
            tool.Allowance(bad)
        except ValueError:
            continue
        check(False, f"this is no allowance: {bad}")


def main():
    moved()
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
    effect = os.path.join(tempfile.mkdtemp(prefix="liberafx-instructions-"), "one.lfxproj")
    with open(effect, "w", encoding="utf-8") as stream:
        json.dump(EFFECT, stream)

    def run(answers, *more):
        with mock.patch.object(tool, "inspect", lambda converter, effect, engine: answers[converter]), mock.patch.object(sys, "argv", ["tool", "old", "new", effect, *more]), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            return tool.main(), output.getvalue()
    check(run({"old": (text, ""), "new": (text, "")})[0] == 0, "equal: exit code 0")
    code, output = run({"old": (text, ""), "new": (text, "")}, "--allow", "x: numbers: no need")
    check(code == 1 and "nothing needed: x: numbers" in output, "an allowance that nothing needed is named, and the exit code is 1")
    check(run({"old": (text, ""), "new": (joined(programs(text)[1:]), "")})[0] == 1, "different: exit code 1")
    code, output = run({"old": (text, ""), "new": (None, "broken")})
    check(code == 1 and "only the converter before reads it: broken" in output, "an effect that only one converter reads is a difference")
    code, output = run({"old": (None, "why"), "new": (None, "why")})
    check(code == 1 and "not compared" in output and "why" in output, "nothing compared is no success")
    shutil.rmtree(os.path.dirname(effect))
    print(f"PASS comparing instructions: {len(texts)} texts in another order; planted and found: " + ", ".join(f"{what} {count}" for what, count in sorted(found.items())))


if __name__ == "__main__":
    main()
