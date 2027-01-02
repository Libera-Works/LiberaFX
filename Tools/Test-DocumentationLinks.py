"""Checks that every local link and image in README.md, the README.md of each top folder and docs/**/*.md leads to a file, and that
every top folder has a README.md. No web address is opened. What the GitHub workflows build and run must exist too, and the
marks in the English and Japanese moving-from guides must be the same. A name that a link jumps to stands at the same heading in both
languages of a page. A code block under <!-- code: path --> is in that file word for word.

  python Tools/Test-DocumentationLinks.py"""
import re
import sys
from pathlib import Path

from liberatools import doc_links, engine_run, paths


def guides_that_differ(repository: Path) -> list[str]:
    """The guides for people who come from another tool: the English and the Japanese tables have the same marks in the same order."""
    def marks(guide: Path) -> list[str]:
        return re.findall(r'^\|[^|]*\| ([✓↔✗])', guide.read_text(encoding='utf-8'), re.MULTILINE) if guide.is_file() else []
    found, site = [], repository / 'docs/site'
    for name in sorted({guide.name for folder in (site, site / 'ja') for guide in folder.glob('moving-from-*.md')}):
        english, japanese = marks(site / name), marks(site / 'ja' / name)
        if english != japanese:
            row = next((row for row, (one, other) in enumerate(zip(english, japanese), 1) if one != other), min(len(english), len(japanese)) + 1)
            found.append(f'docs/site/{name}: the marks differ from docs/site/ja/{name}, first in row {row} of the marked rows')
    return found


def main() -> int:
    engine_run.open_output()
    repository = paths.REPOSITORY
    if broken := [*doc_links.folders_without_readme(repository), *doc_links.broken(repository), *doc_links.missing_in_workflows(repository),
                  *guides_that_differ(repository), *doc_links.anchors_elsewhere(repository), *doc_links.dead_anchors(repository), *doc_links.other_code(repository),
                  *doc_links.unknown_menus(repository)]:
        print('\n'.join(broken), file=sys.stderr)
        return 1
    print('Local documentation links and referenced image files exist. No URLs were fetched.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
