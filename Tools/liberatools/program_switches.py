"""#260: which .NET switches a change to Tests/Program.cs touches.

Tests/Program.cs registers every .NET switch. read_blocks splits the bodies of the Program class's methods into top-level
statements (lines at 8 spaces; "        {" and "        }" belong to the statement above them):
        if (args is ["--name", ...])          <- one statement: the if, its braces and body
        {
            ...
        }
A statement of the form `if (args... is not [...])` (the editor checks' guard) runs to the end of its method: the code after
it is that switch's body. Lines outside every statement (method signatures, usings, other classes) and statements naming no
switch are shared: a change there runs every .NET test.

every_suite says which switches are tests: run-dotnet-suites.py runs them all, and Select-Tests.py --check wants each in a feature."""
import dataclasses
import re

PROGRAM = 'Tests/Program.cs'
# Not suites: fixture writers, tools and engine-bound switches. --vm-ir-* are measurement tools (#270) that write into a
# folder they are given; --*-timings print times that somebody reads; --*-child is the second process a suite starts itself
# (--recovery starts --recovery-child, with a folder, a mode and a project): without its arguments it can only fail.
_NOT_SUITES = re.compile(
    'fixture|save-sample|relayout-samples|show-graph|card-sizes|graph-open-times|godot|unity|unreal|viewer-discovery|real-rhi|live-game|write-authoring|inspector-plugins-|breakpoint|'
    'engine-parity|ui-review|audit|crash-report-extension|regenerate|past-assets-|^--vm-ir-|-timings$|-child$|^--shader-sdk$|^--solidify-meshes$|^--all-documentation$')
# Suites the name filter above would leave out although they are tests; the other live-game switches write fixtures for engine runs.
_STILL_SUITES = {'--live-game-asset-override', '--live-game-editor-ui', '--viewer-discovery', '--crash-report-extension',
                 '--field-ui-review', '--matrix-ui-review'}


def named_switches(program: str) -> set[str]:
    """Every switch that the text of Tests/Program.cs names."""
    return set(re.findall(r'"(--[a-z0-9-]*)"', program))


def every_suite(known: set[str]) -> set[str]:
    return {switch for switch in known if not _NOT_SUITES.search(switch)} | _STILL_SUITES


@dataclasses.dataclass
class Block:
    start: int          # line numbers from 1, both included
    end: int
    names: set[str]     # the "--switch" literals it names
    tests: set[str]     # those a feature lists
    args_if: bool


def read_blocks(lines: list[str], known: set[str]) -> list[Block] | None:
    """None for a layout it cannot read."""
    def next_line(pattern: str, start: int) -> int:
        return next((number for number in range(start, len(lines)) if re.match(pattern, lines[number])), len(lines))
    i = next_line(r'internal static class Program\b', 0) + 1
    if i > len(lines):
        return None
    blocks: list[Block] = []
    while i < len(lines) and not lines[i].startswith('}'):
        if not re.match(r'\s{4}(?:private |public |internal )?static \S.*\(', lines[i]):
            i += 1
            continue
        # A method: its body opens with "    {" and ends at the next "    }".
        body = next_line(r'\s{4}\{\s*$', i + 1) + 1
        close = next_line(r'\s{4}\}\s*$', body)
        if close >= len(lines):
            return None
        starts = [number for number in range(body, close) if re.match(r'\s{8}[^\s{}]', lines[number])]
        for first, after in zip(starts, [*starts[1:], close]):
            guard = re.match(r'\s{8}if \(args.*\bis not \[', lines[first])
            end = close if guard else after
            names = set(re.findall('"(--[A-Za-z0-9][A-Za-z0-9-]*)"', '\n'.join(lines[first:end])))
            blocks.append(Block(first + 1, end, names, names & known, bool(re.match(r'\s{8}if \(args', lines[first]))))
            if guard:
                break
        i = close + 1
    return blocks


def changed_switches(diff: list[str], lines: list[str], known: set[str]) -> set[str] | None:
    """The switches of the blocks a `git diff -U0` changes; lines is the new text. None when the change is (also) elsewhere,
    or the layout cannot be read."""
    blocks = read_blocks(lines, known)
    if blocks is None:
        return None
    hunks: list[tuple[int, int, list[str]]] = []
    for line in diff:
        if match := re.match(r'@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@', line):
            hunks.append((int(match[1]), int(match[2] or 1), []))
        elif hunks and line.startswith('-') and not line.startswith('---'):
            hunks[-1][2].append(line[1:])

    def block_at(number: int) -> Block | None:
        return next((block for block in blocks if block.start <= number <= block.end), None)
    switches: set[str] = set()
    for start, count, removed in hunks:
        touched = []
        for number in range(start, start + count):
            if block := block_at(number):
                touched.append(block)
            elif lines[number - 1].strip():
                return None
        if not count:
            # A pure deletion after line start: whole removed blocks need no test; otherwise the block around it.
            text = [line for line in removed if line.strip()]
            if text and re.match(r'\s{8}if \(', text[0]) and re.match(r'\s{8}\}\s*$', text[-1]):
                continue
            block = block_at(start)
            if not block or block.end == start:
                return None
            touched.append(block)
        if any(not block.names for block in touched):
            return None
        # A block of fixture-writer switches only (no feature lists them) needs no .NET test: fixtures-regen covers it.
        switches.update(*(block.tests for block in touched))
    return switches
