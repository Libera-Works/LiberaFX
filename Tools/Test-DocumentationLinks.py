"""Checks that every local link and image in README.md, the README.md of each top folder and docs/**/*.md leads to a file, and that
every top folder has a README.md. No web address is opened. What the GitHub workflows build and run must exist too.

  python Tools/Test-DocumentationLinks.py"""
import sys

from liberatools import doc_links, engine_run, paths


def main() -> int:
    engine_run.open_output()
    repository = paths.REPOSITORY
    if broken := [*doc_links.folders_without_readme(repository), *doc_links.broken(repository), *doc_links.missing_in_workflows(repository)]:
        print('\n'.join(broken), file=sys.stderr)
        return 1
    print('Local documentation links and referenced image files exist. No URLs were fetched.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
