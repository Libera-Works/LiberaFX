"""Checks that every local link and image in README.md and docs/**/*.md leads to a file. No web address is opened.
What the GitHub workflows build and run must exist too.

  python Tools/Test-DocumentationLinks.py"""
import sys

from liberatools import doc_links, engine_run, paths


def main() -> int:
    engine_run.open_output()
    if broken := doc_links.broken(paths.REPOSITORY) + doc_links.missing_in_workflows(paths.REPOSITORY):
        print('\n'.join(broken), file=sys.stderr)
        return 1
    print('Local documentation links and referenced image files exist. No URLs were fetched.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
