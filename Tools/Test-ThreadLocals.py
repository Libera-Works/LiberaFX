#!/usr/bin/env python3
"""No thread_local of Core or a plugin has a destructor: GCC on Windows runs it after the memory of the thread is gone, and the game crashes when a
thread ends.

The compiler knows the type, so the proof stands in the code, in the same file as the variable:
    thread_local State state{};
    static_assert(std::is_trivially_destructible_v<decltype(state)>);
This check refuses a thread_local without that line. What needs a destructor (a vector that keeps its memory) belongs to the object that the
caller keeps; in the Godot plugin perThread (LiberaFxGodotGpuWork.h) keeps what belongs to a thread.

Usage: python Tools/Test-ThreadLocals.py [repository root]"""
import re
import sys
from pathlib import Path

from liberatools.json_readers import C_COMMENT, CPP

# Up to the initial value or the end; the name is the last word before it.
DECLARED = re.compile(r'\bthread_local\b([^;={(\[]*)')


PARTS = 'Core', 'Plugins'


def names(text: str) -> list[str]:
    """The thread_local variables of a file."""
    return [words[-1] if (words := re.findall(r'\w+', match[1])) else '?' for match in DECLARED.finditer(text)]


def unproven(text: str) -> list[str]:
    """Those without the line that proves it."""
    text = C_COMMENT.sub(' ', text)
    return [name for name in names(text)
            if not re.search(rf'static_assert\s*\(\s*std\s*::\s*is_trivially_destructible_v\s*<\s*decltype\s*\(\s*{re.escape(name)}\s*\)\s*>', text)]


def self_test() -> None:
    proof = 'static_assert(std::is_trivially_destructible_v<decltype({})>);'
    for text, wanted in (
            ('static thread_local auto cards = std::vector<int>{};', ['cards']),
            ('thread_local std::pair<A, B> both{};', ['both']),
            ('inline thread_local P::State P::state_{};', ['state_']),
            ('thread_local int words[4];', ['words']),
            ('thread_local State state(1);', ['state']),
            ('thread_local State a{};\n' + proof.format('a'), []),
            ('thread_local State a{}; thread_local State b{};\n' + proof.format('a'), ['b']),
            ('thread_local State a{};\n// ' + proof.format('a'), ['a']),
            ('// thread_local State a{};', []),
            ('auto text = "thread_local State a;";', [])):
        assert unproven(text) == wanted, (text, unproven(text), wanted)


def main() -> int:
    self_test()
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    count, faults = 0, []
    for path in sorted(path for part in PARTS for path in (root / part).rglob('*')):
        if path.suffix.lower() not in CPP:
            continue
        text = path.read_text(encoding='utf-8', errors='replace')
        if 'thread_local' not in text:
            continue
        count += len(names(C_COMMENT.sub(' ', text)))
        faults += [f'{path.relative_to(root).as_posix()}: {name}' for name in unproven(text)]
    for fault in faults:
        print(f'FAIL: {fault} is thread_local, and nothing proves that it has no destructor')
    if faults:
        print('Put static_assert(std::is_trivially_destructible_v<decltype(name)>); behind it. If that does not compile, give the value to an '
              'object that the caller keeps: GCC on Windows runs the destructor after the memory is gone.')
    elif not count:
        faults = ['none found']
        print('FAIL: no thread_local found in Core: is this the root of the repository?')
    else:
        print(f'PASS: {count} thread_local variables in Core and the plugins, and the compiler proves for each that it has no destructor')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())
