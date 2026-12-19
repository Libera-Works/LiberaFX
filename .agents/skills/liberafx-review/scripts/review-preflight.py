"""Prints what a LIBERA FX review starts from: branch, working tree, HEAD, recent commits, files, change summaries. Changes nothing.

  python review-preflight.py      (in the repository)"""
import os
import subprocess
import sys

SECTIONS = {
    'Branch and working tree': ['status', '--short', '--branch'], 'HEAD': ['log', '-1', '--format=%H%n%h %s%n%ci'],
    'Recent commits': ['log', '-8', '--oneline', '--decorate'], 'Top-level files': [],
    'Diff summary (working tree)': ['diff', '--stat'], 'Diff summary (staged)': ['diff', '--cached', '--stat']}


def git(*arguments: str) -> str:
    return subprocess.run(['git', *arguments], capture_output=True, check=True).stdout.decode('utf-8', 'replace').rstrip()


def main() -> int:
    sys.stdout.reconfigure(errors='backslashreplace')
    try:
        root = git('rev-parse', '--show-toplevel')
    except subprocess.CalledProcessError:
        print('ERROR: the current directory is not inside a Git repository.', file=sys.stderr)
        return 2
    print(f'=== Repository ===\n{root}')
    for title, command in SECTIONS.items():
        print(f'\n=== {title} ===\n' + (git(*command) if command else '\n'.join(sorted(os.listdir(root)))))
    return 0


if __name__ == '__main__':
    sys.exit(main())
