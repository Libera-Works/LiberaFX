"""The local links and images in the documentation: README.md, the README.md of each top folder and docs/**/*.md."""
import os
import re
import subprocess
import urllib.parse
from collections.abc import Iterator
from pathlib import Path

_CODE = re.compile(r'```.*?```', re.DOTALL)
_LINKS = (re.compile(r'!?\[[^\]\r\n]*\]\(([^\s)]+)(?:\s+"[^"]*")?\)'), re.compile(r'<(?:a|img)\b[^>]*?\b(?:href|src)="([^"]+)"', re.IGNORECASE))
_SCHEME = re.compile(r'[A-Za-z][A-Za-z0-9+.-]*:')


def documents(repository: Path) -> list[Path]:
    """Only the files git sees (tracked, or new and not ignored): a local folder kept out of git (for example one listed in
    .git/info/exclude) is never published, so its links are not checked."""
    listed = subprocess.run(['git', '-C', str(repository), 'ls-files', '-z', '--cached', '--others', '--exclude-standard', '--', 'README.md', ':(glob)*/README.md', 'docs/*.md'],
                            capture_output=True, check=True).stdout.decode()
    return [repository / name for name in sorted(set(listed.split('\0')) - {''}) if (repository / name).is_file()]


def folders_without_readme(repository: Path) -> list[str]:
    """#366: every top folder says in its README.md what is in it (.github and the like do not)."""
    listed = subprocess.run(['git', '-C', str(repository), 'ls-files', '-z'], capture_output=True, check=True).stdout.decode()
    folders = {name.split('/', 1)[0] for name in listed.split('\0') if '/' in name and not name.startswith('.')}
    return [f'{folder}: has no README.md' for folder in sorted(folders) if not (repository / folder / 'README.md').is_file()]


def targets(document: Path) -> Iterator[str]:
    """What the document links to on this machine: no web addresses, no part after # or ?."""
    text = _CODE.sub('', document.read_text(encoding='utf-8-sig'))
    for pattern in _LINKS:
        for written in pattern.findall(text):
            target = urllib.parse.unquote(re.split('[#?]', written, maxsplit=1)[0])
            # A Liquid value ({{ site.data... }}) is filled in by the Pages build and checked on the rendered page.
            if target and not target.startswith(('http://', 'https://', 'mailto:', '{{')):
                yield target


def resolve(repository: Path, document: Path, target: str) -> Path | None:
    """The place in the repository that the link means, None when it is outside."""
    if target.startswith(('/', '\\')) or _SCHEME.match(target):
        return None
    path = Path(os.path.normpath(document.parent / target))
    return path if path.is_relative_to(repository) else None


def broken(repository: Path) -> list[str]:
    """One line for each link that leads nowhere."""
    found = []
    for document in documents(repository):
        for target in targets(document):
            path = resolve(repository, document, target)
            if not path or not path.exists():
                found.append(f"{document.relative_to(repository).as_posix()}: {'missing' if path else 'not in the repository'}: {target}")
    return found


def linked(repository: Path) -> set[Path]:
    """Every place in the repository that a document links to."""
    return {path for document in documents(repository) for target in targets(document) if (path := resolve(repository, document, target))}


def missing_in_workflows(repository: Path) -> list[str]:
    """What GitHub alone builds or runs must exist: no local test goes through the workflows (#366, a moved folder). sdk/ is the SDK a job downloads."""
    written = re.compile(r'(?:cmake -S |(?<![\w./$-]))((?<=cmake -S )[\w./-]+|(?:[\w.-]+/)+[\w.-]+\.(?:csproj|slnx|py)|[\w.-]+\.(?:csproj|slnx))')
    return [f'{file.relative_to(repository).as_posix()}:{number}: missing: {name}'
            for file in sorted((repository / '.github/workflows').glob('*.yml'))
            for number, line in enumerate(file.read_text(encoding='utf-8').splitlines(), 1)
            for name in written.findall(line) if not name.startswith('sdk/') and not (repository / name).exists()]
