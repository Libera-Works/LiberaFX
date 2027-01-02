"""Compares the instructions that two converters make of each card, in any order: proof I of docs/design/nodes-out-of-the-body.md, section 7.

    python Tools/Compare-ConverterInstructions.py <converter before> <converter after> [<effect or folder> ...] [--engine <id> ...] [--allow "<card>: <rule>: <reason>" ...]

It is for a node whose content moves from the code into its file. The unit is the card of the author: all instructions that lead back to it, in any order. Two cards are
the same when each instruction of one stands in the other as often, with the same operation, type and settings, and reads the same. What it reads is followed back to
the values and to the other cards: another card counts by its name, as what changed inside it is told there; only a result that is a fixed number is compared here too.
A node that no name of the effect leads to is a card of its own. The nodes of the Spawn and Update of GPU particles are numbered by their order, so there only the
calculations are compared, for the whole program; whose they are is not seen.

Each card has one of three answers: the same; different as an allowance says; red. Nothing is allowed by itself. An allowance is given for one run, for a node by its word in
Carina ("remap") or for one card by its place ("Fountain/update/box"; "(numbered)" is a program without names; * and ? are allowed), and with a reason. An allowance
that nothing needed is a mistake too. The rules, of which the tool checks the first six itself:

    numbers         a number of the card has or has no instruction of its own (Constant, Parameter, and a Move of them); its value is compared
    ahead           what reads only fixed numbers may be calculated by the converter; the tool calculates it too
    unread          a line that nothing with an effect reads is gone or new; one that is on both sides has to be the same
    shared          a value that other cards calculate too has the card in its list, or not
    twice           the same calculation stands more or less often
    becomes A -> B  the operation A is B now and reads the same ("becomes Multiply Float -> Divide Float")
    new A, gone A   the operation A stands only after, or only before; what reads it is still compared. The tool takes this on trust: a wrong instruction of this
                    operation passes too. Use it last.

Two limits. A wrong owner is not seen in the Spawn and Update of GPU particles. A wrong result that is a fixed number is red at the card that reads it, not at the card
that made it.

A converter is its program or the folder with it. Without an effect it takes the bundled samples and the fixtures of Tests/Fixtures/Nodes, which have the cards that no
sample has. It reads the text of "LiberaFxConverter inspect --pyxis". That text does not have the keys of a curve, the cases of a choice, the way of a Signal and the tables of
a package, so equal bytes of the other effects (Compare-ConverterPackages.py) and the tests of values stay part of the proof.
Exit code 0: no card is red and each allowance was needed. An effect that neither converter can read alone is named, as it is not compared."""
import argparse
import collections
import concurrent.futures
import fnmatch
import glob
import hashlib
import itertools
import json
import os
import re
import subprocess
import sys
import uuid

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT = ("Editor/Assets/Samples", "Tests/Fixtures/Nodes")
HEAD = re.compile(r"^(\S.*): \d+ instructions$")
RESULT = re.compile(r"^(v\d+) = ")
PART = r"v\d+(?:\.\w+|\[\d+\])*"
READS = re.compile(rf"(?:^| )({PART}(?:, {PART})*)$")

NUMBERED = re.compile(r"\((?:(?:spawn|update|r)\d{5}|w\d+)\)")
PINS = ("a", "b", "c", "d", "x", "y", "z", "w", "value")
NUMBER = re.compile(r"(?:Constant|Parameter) (?:Float|U?Int)\d? (.+)")
RULES = ("numbers", "ahead", "unread", "shared", "twice", "becomes", "new", "gone")


class Instruction:
    """`does` without what it reads; `reads` as (instruction, part of it); `nodes` as the text names them. Cards.settle gives `cards`, and `gives`: the nodes whose result it is."""
    __slots__ = ("does", "nodes", "reads", "result", "value", "cards", "gives")

    def __init__(self, does, nodes, reads, result):
        self.does, self.nodes, self.reads, self.result, self.cards, self.gives = does, nodes, reads, result, nodes, nodes
        self.value = hashlib.sha256(repr((does, [(item.value, part) for item, part in reads])).encode()).hexdigest()

    def text(self):
        return f"{self.does} <- [{'; '.join(f'{item.does}{part} of ' + ' = '.join(sorted(item.cards)) for item, part in self.reads)}]"


def parse(text):
    """The programs of a text, as (name, instructions)."""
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
        item = Instruction(work, frozenset({first, *(also.split(", ") if also else [])}), reads, name is not None)
        if name:
            values[name] = item
        programs[-1][1].append(item)
    return programs


def contents(converter):
    """The nodes with a content that a converter has: their names and the words that its lines may have."""
    folder = converter if os.path.isdir(converter) else os.path.dirname(converter)
    found = {}
    for path in glob.glob(os.path.join(folder, "Assets", "Nodes", "*.json")):
        with open(path, encoding="utf-8-sig") as stream:
            node = json.load(stream)
        if not node.get("content"):
            continue
        words = {name[1] for line in node["content"] if (name := re.match(r"\s*`?(\w+)`?\s*=", line))}
        pins = {item["id"] for item in [*(node.get("inputPorts") or []), *(node.get("parameters") or [])]}
        found[f"{node['namespace']}.{node['kind']}"] = sorted(words | pins | {pin + end for pin in pins for end in ("#card", "#wide")})
    return found


class Cards:
    """The cards of an effect: what the names and ids of a text lead back to."""

    def __init__(self, effect=None, nodes=None):
        self.names, self.lines = {}, {}
        for graph, text in (effect or {}).get("graphs", {}).items():
            path = "" if graph == "main" else graph + "/"
            words = {found[1].strip("`"): found[2] or "" for line in text.get("code", []) if (found := re.match(r"\s*(`[^`]+`|\w+)\s*(?:=\s*(?:([\w.]+)\()?|:)", line))}
            for name in words.keys() | text.get("ids", {}).keys():
                # A line without an id has the one of its place (EffectReader.DerivedId).
                card = text.get("ids", {}).get(name) or str(uuid.UUID(bytes_le=hashlib.sha256(
                    f"LiberaFx.line:{uuid.UUID(effect.get('assetId') or str(uuid.UUID(int=0)))}:{path}{name}".encode()).digest()[:16]))
                self.names[path + name] = words.get(name, "")
                self.name(uuid.UUID(card), path + name)
                # The line of a content, and the node that the code of the node made before, have the same id (NodeContent.Id).
                for node, roles in (nodes or {}).items():
                    for role in roles:
                        self.name(uuid.UUID(bytes=hashlib.sha256(f"{node}.v1:{uuid.UUID(card)}:{role}".encode()).digest()[:16]), f"{path}{name}/{role}")

    def name(self, identity, line):
        self.lines[f"({str(identity)[:8]})"] = line
        for pin in PINS:
            # One number for a wide pin: the node between has an id of the reader and its pin (GraphPolymorphism.Lower).
            wide = uuid.UUID(bytes_le=hashlib.sha256(f"LiberaFx.broadcast:{identity}:{pin}".encode()).digest()[:16])
            self.lines[f"({str(wide)[:8]})"] = f"{line}/{pin}"

    def line(self, node):
        return "(numbered)" if NUMBERED.fullmatch(node) else self.lines.get(node, node)

    def card(self, node):
        line = self.line(node)
        above = line
        while above and above not in self.names:
            above = above.rpartition("/")[0]
        return above or line

    def settle(self, before, after):
        """Gives each instruction of two programs its lines and its cards."""
        for items in (before, after):
            readers = collections.defaultdict(list)
            for item in items:
                item.cards = frozenset(self.card(node) for node in item.nodes)
                for value, _ in item.reads:
                    readers[id(value)].append(item)
            for item in items:
                item.nodes = frozenset(self.line(node) for node in item.nodes) - {"(numbered)"}
            for item in items:
                item.gives = item.nodes - {node for reader in readers[id(item)] for node in reader.nodes}


class Allowance:
    def __init__(self, text):
        parts = [part.strip() for part in text.split(": ", 2)]
        if len(parts) != 3 or not all(parts) or parts[1].split()[0] not in RULES:
            raise ValueError(f'an allowance is "<card>: <rule>: <reason>", and the rule one of {", ".join(RULES)}: {text!r}')
        self.text, self.where, self.used = text, parts[0], 0
        self.rule, _, self.what = parts[1].partition(" ")
        if (self.rule in ("becomes", "new", "gone")) != bool(self.what) or self.rule == "becomes" and " -> " not in self.what:
            raise ValueError(f"the rule needs its operation, or has none: {text!r}")

    def fits(self, card, cards):
        # A card of a group, or one without a name, has no word.
        return fnmatch.fnmatchcase(card, self.where.replace("[", "[[]")) or cards.names.get(card, "").lower() == self.where.lower()


def numbers_of(text):
    try:
        return tuple(float(part) for part in text.strip("()").split(", "))
    except ValueError:
        return None


def calculated(does, given):
    """What an instruction gives that reads only numbers; None where the tool does not know the operation."""
    words = does.split()
    work = words[2] if words[0].startswith("Call") and len(words) > 2 else words[0]
    if work == "Move" and len(given) == 1:
        return given[0]
    if work == "Broadcast" and len(given) == 1 and len(given[0]) == 1 and words[1][-1].isdigit():
        return given[0] * int(words[1][-1])
    if work.startswith("Compose"):
        return tuple(itertools.chain(*given))
    two = {"Add": lambda a, b: a + b, "Subtract": lambda a, b: a - b, "Multiply": lambda a, b: a * b, "Divide": lambda a, b: a / b if b else None, "Max": max, "Min": min}.get(work)
    if two is None or len(given) != 2 or len(given[0]) != len(given[1]):
        return None
    made = tuple(two(a, b) for a, b in zip(*given))
    return None if None in made else made


class Comparison:
    """One card in two programs."""

    def __init__(self, card, allowances):
        self.card, self.allowances = card, allowances
        self.rules = collections.defaultdict(list)
        for item in allowances:
            self.rules[item.rule].append(item)
        self.known, self.given = {}, {}

    def number(self, item):
        """The value of an instruction that is a fixed number or reads only fixed ones."""
        if id(item) not in self.given:
            found = NUMBER.fullmatch(item.does)
            made = numbers_of(found[1]) if found else None
            if not found and item.reads:
                given = [self.number(value) if not part else None for value, part in item.reads]
                made = calculated(item.does, given) if None not in given else None
            self.given[id(item)] = made
        return self.given[id(item)]

    def plain(self, item):
        """A number that nothing calculates."""
        return bool(NUMBER.fullmatch(item.does)) or item.does.startswith("Move ") and len(item.reads) == 1 and not item.reads[0][1] and self.plain(item.reads[0][0])

    def equal_numbers(self, one, other):
        return bool(self.rules["numbers" if self.plain(one) and self.plain(other) else "ahead"]) and self.differ(one, other) is False

    def differ(self, one, other):
        """Whether two fixed numbers differ; None where one of them is not fixed."""
        a, b = self.number(one), self.number(other)
        if a is None or b is None:
            return None
        return len(a) != len(b) or any(abs(x - y) > 1e-6 * max(1, abs(x), abs(y)) for x, y in zip(a, b))

    def says_the_same(self, one, other):
        return one.does == other.does or any([one.does, other.does] == rule.what.split(" -> ") for rule in self.rules["becomes"])

    def same(self, one, other):
        """Two instructions of the card."""
        key = id(one), id(other)
        if key not in self.known:
            self.known[key] = self.says_the_same(one, other) and one.result == other.result and len(one.reads) == len(other.reads) and \
                all(part == there and self.reads_the_same(value, now) for (value, part), (now, there) in zip(one.reads, other.reads))
        return self.known[key]

    def reads_the_same(self, one, other):
        if self.equal_numbers(one, other):
            return True
        if self.card in one.cards and self.card in other.cards:
            return self.same(one, other)
        # Of another card: the result of a line that both sides name, or the same calculation of one and the same card. A result that is calculated ahead has no other
        # place than this where a wrong number is seen.
        return bool(one.gives & other.gives) and not self.differ(one, other) or bool(one.cards & other.cards) and self.calculates_the_same(one, other)

    def calculates_the_same(self, one, other):
        """Without a look at whose it is, for a value that several cards have together."""
        key = id(one), id(other), "value"
        if key not in self.known:
            self.known[key] = one.value == other.value or self.equal_numbers(one, other) or self.says_the_same(one, other) and len(one.reads) == len(other.reads) and \
                all(part == there and self.calculates_the_same(value, now) for (value, part), (now, there) in zip(one.reads, other.reads))
        return self.known[key]

    def run(self, before, after):
        """(red lines, how many instructions each allowance explains)."""
        sides = [[item for item in items if self.card in item.cards] for items in (before, after)]
        left = [[], list(sides[1])]
        for item in sides[0]:
            partner = next((other for other in left[1] if self.same(item, other)), None)
            if partner is None:
                left[0].append(item)
                continue
            left[1].remove(partner)
            if item.does != partner.does:
                self.use(next(rule for rule in self.rules["becomes"] if rule.what == f"{item.does} -> {partner.does}"))
        for side, items, others in ((0, before, after), (1, after, before)):
            if left[side]:
                idle = self.idle(items) if self.rules["unread"] else set()
                left[side] = [item for item in left[side] if not self.explained(side, item, idle, sides, others)]
        return self.lines(*left)

    @staticmethod
    def idle(items):
        """What nothing with an effect reads."""
        live, look = set(), [item for item in items if not item.result]
        while look:
            item = look.pop()
            if id(item) not in live:
                live.add(id(item))
                look += [value for value, _ in item.reads]
        return {id(item) for item in items} - live

    def use(self, rule):
        rule.used += 1
        self.explains[rule.text] += 1
        return True

    explains = None

    def explained(self, side, item, idle, sides, others):
        first = {name: rules[0] for name, rules in self.rules.items() if rules}
        if "numbers" in first and self.plain(item) and self.number(item) is not None:
            return self.use(first["numbers"])
        if "ahead" in first and item.result and not self.plain(item) and self.number(item) is not None:
            return self.use(first["ahead"])
        if id(item) in idle and not any(other.gives & item.gives for other in sides[1 - side]):
            return self.use(first["unread"])
        if "twice" in first and item.result and any(self.same(*((item, other) if side == 0 else (other, item))) for other in sides[1 - side]):
            return self.use(first["twice"])
        if "shared" in first and item.result and any(
                self.card not in other.cards and other.cards & item.cards and self.calculates_the_same(*((item, other) if side == 0 else (other, item))) for other in others):
            return self.use(first["shared"])
        for rule in self.rules["new" if side else "gone"]:
            if fnmatch.fnmatchcase(item.does, rule.what):
                return self.use(rule)
        return False

    @staticmethod
    def lines(gone, new):
        """An instruction behind a changed one differs too, but not in what it says itself. Only the first ones are of use to a reader."""
        counts = [collections.Counter(item.text() for item in items) for items in (gone, new)]
        same = counts[0] & counts[1]
        lines = [f"{sign} {text}" + (f"  ({times} times)" if times > 1 else "") for sign, count in zip("-+", counts) for text, times in (count - same).items()]
        behind = sum(same.values())
        return lines + [f"{behind} more instruction(s) say the same and read a changed value"] * bool(behind)


def compare_programs(before, after, cards, allowances):
    """For each card of two programs: its name, the red lines, and how many instructions each allowance explains."""
    cards.settle(before, after)
    for card in sorted({card for item in (*before, *after) for card in item.cards}):
        comparison = Comparison(card, [item for item in allowances if item.fits(card, cards)])
        comparison.explains = collections.Counter()
        yield card, comparison.run(before, after), comparison.explains


def compare(before, after, cards=None, allowances=(), answers=None):
    """What is red between two texts, as lines; empty when nothing is. `answers` counts the cards by their answer, and has what was allowed."""
    cards, answers = cards or Cards(), answers if answers is not None else {}
    sides = []
    for text in (before, after):
        programs = collections.defaultdict(list)
        for name, items in parse(text):
            programs[name].append(items)
        sides.append(programs)
    lines = []
    for name in sorted(sides[0].keys() | sides[1].keys()):
        old, new = sides[0].get(name, []), sides[1].get(name, [])
        # Several programs of one name: the equal ones first, then the others in their order.
        pairs, left = [[items, None] for items in old], list(new)
        for said in (lambda item: (item.value, item.nodes), lambda item: item.value):
            for pair in pairs:
                equal = None if pair[1] else next((other for other in left if collections.Counter(map(said, pair[0])) == collections.Counter(map(said, other))), None)
                if equal:
                    left.remove(equal)
                    pair[1] = equal
        for pair in pairs:
            if pair[1] is None and left:
                pair[1] = left.pop(0)
        for items, other in pairs:
            if other is None:
                lines.append(f"{name}: only before, {len(items)} instructions")
                continue
            red = []
            for card, found, explains in compare_programs(items, other, cards, allowances):
                answer = "red" if found else "allowed" if explains else "same"
                answers[answer] = answers.get(answer, 0) + 1
                red += [f"  {card}"] + ["    " + line for line in found] if found else []
                if explains and not found:
                    answers.setdefault("what", []).append(f"{name}, {card}: " + "; ".join(f"{rule} ({times})" for rule, times in explains.items()))
            lines += [name] + red if red else []
        lines += [f"{name}: only after, {len(items)} instructions" for items in left]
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
    parser.add_argument("--allow", action="append", default=[], metavar='"<card>: <rule>: <reason>"', help="a difference that is meant; see above")
    parser.add_argument("--verbose", action="store_true", help="also each card that an allowance explains")
    arguments = parser.parse_args()
    try:
        allowances = [Allowance(text) for text in arguments.allow]
    except ValueError as error:
        parser.error(str(error))
    nodes = {**contents(arguments.before), **contents(arguments.after)}
    answers = {}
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
            with open(file, encoding="utf-8-sig") as stream:
                cards = Cards(json.load(stream), nodes)
            if lines := compare(before, after, cards, allowances, answers):
                different.append([name] + ["  " + line for line in lines])
    for lines in different:
        print("\n".join(lines))
    for line in unread:
        print(f"not compared, as neither converter reads it alone: {line}")
    if arguments.verbose:
        print("\n".join(answers.get("what", [])))
    unused = [item.text for item in allowances if not item.used]
    for text in unused:
        print(f"an allowance that nothing needed: {text}")
    print(f"cards: {answers.get('same', 0)} the same, {answers.get('allowed', 0)} different as allowed, {answers.get('red', 0)} red")
    print(f"{compared} effects compared, {instructions} instructions before; {len(different)} differ, {len(unread)} not compared")
    return 0 if compared and not different and not unused else 1


if __name__ == "__main__":
    sys.exit(main())
