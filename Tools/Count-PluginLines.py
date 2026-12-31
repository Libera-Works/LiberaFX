"""Counts the lines of the engine plugins by part and module (docs/design/foundation-2.md 2.6).

  python Tools/Count-PluginLines.py [--commit <commit>] [--modules] [--than <commit>]

All lines of C++, C# and GDScript, without generated files, samples and shaders. Tools/plugin-parts/<engine>.json says which part a file
is; lines below #if WITH_EDITOR, UNITY_EDITOR or LIBERAFX_GODOT_TEST_HOOKS count for the editor or the tests. --than shows the difference
from an earlier commit, sorted with the parts of today: a file that moved counts for its place at that time."""
import argparse
import sys

from liberatools import engine_run, plugin_parts


def table(rows: list[tuple]) -> None:
    widths = [max(len(str(row[column])) for row in rows) for column in range(len(rows[0]))]
    for row in rows:
        print('  '.join(str(cell).ljust(width) if not index else str(cell).rjust(width) for index, (cell, width) in enumerate(zip(row, widths))).rstrip())


def main() -> int:
    engine_run.open_output()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--commit', default='', help='count this commit, else the working folder')
    parser.add_argument('--than', default='', help='show the difference from this commit')
    parser.add_argument('--modules', action='store_true', help='the modules of each part too')
    options = parser.parse_args()
    now = {engine: plugin_parts.count(plugin_parts.read(plugin_parts.load(engine), commit=options.commit)) for engine in plugin_parts.ENGINES}
    then = {engine: plugin_parts.count(plugin_parts.read(plugin_parts.load(engine), commit=options.than)) for engine in plugin_parts.ENGINES} if options.than else None

    def cell(engine: str, part: str, module: str = '') -> str:
        def lines(counted):
            return counted[engine][part][module] if module else sum(counted[engine][part].values())
        return f'{lines(now):,}' + (f' ({lines(now) - lines(then):+,})' if then else '')
    table([('Lines', *plugin_parts.ENGINES), *((part, *(cell(engine, part) for engine in plugin_parts.ENGINES)) for part in plugin_parts.PARTS)])
    if options.modules:
        for engine in plugin_parts.ENGINES:
            for part in plugin_parts.PARTS:
                print(f'\n{engine}, {part}')
                table([(name, cell(engine, part, name)) for name, _ in now[engine][part].most_common()] or [('-', '')])
    return 0


if __name__ == '__main__':
    sys.exit(main())
