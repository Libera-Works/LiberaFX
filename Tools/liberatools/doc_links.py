"""The local links and images in the documentation: README.md, the README.md of each top folder and docs/**/*.md."""
import json
import os
import re
import subprocess
import urllib.parse
from collections.abc import Iterator
from pathlib import Path

_CODE = re.compile(r'```.*?```', re.DOTALL)
_LINKS = (re.compile(r'!?\[[^\]\r\n]*\]\(([^\s)]+)(?:\s+"[^"]*")?\)'), re.compile(r'<(?:a|img)\b[^>]*?\b(?:href|src)="([^"]+)"', re.IGNORECASE))
_SCHEME = re.compile(r'[A-Za-z][A-Za-z0-9+.-]*:')
_HEADING, _HEADING_ID = re.compile(r'#{1,6}\s+(.*)'), re.compile(r'\s*\{#([^}]*)\}\s*$')
_ANCHOR, _TAG, _MARKED = re.compile(r'<(?:a|span)\b[^>]*?\b(?:id|name)="([^"]+)"', re.IGNORECASE), re.compile(r'<[^>]*>'), re.compile(r'\[([^\]]*)\]\([^)]*\)')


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


def anchors(text: str) -> tuple[dict[str, int], list[str]]:
    """The names a link can jump to, each with the number of its heading (0 above the first), and the headings. An anchor on a line
    of its own belongs to what comes after it. A heading without a name of its own has the one that the site makes from its words."""
    places, headings, waiting, code = {}, [], [], False
    for line in text.splitlines():
        if line.lstrip().startswith('```'):
            code = not code
        if code or not line.strip():
            continue
        names, heading = _ANCHOR.findall(line), _HEADING.match(line)
        if names and not heading and not _TAG.sub('', line).strip():
            waiting += names
            continue
        if heading:
            own, title = _HEADING_ID.search(heading[1]), _HEADING_ID.sub('', heading[1])
            headings.append(title)
            words = re.sub(r'[^\w\- ]', '', _MARKED.sub(r'\1', _TAG.sub('', title)).lower()).strip()
            places.setdefault(own[1] if own else words.replace(' ', '-'), len(headings))
        places.update(dict.fromkeys(waiting + names, len(headings)))
        waiting = []
    return places, headings


def anchors_elsewhere(repository: Path) -> list[str]:
    """One line for each name that stands at another heading in the Japanese page than in the English one: a link to it jumps to the
    wrong section, and nothing else notices. Headings are counted, so both pages need the same number of them."""
    found, site = [], repository / 'docs/site'
    for page in sorted(site.glob('*.md')):
        if not (other := site / 'ja' / page.name).is_file():
            continue
        (english, titles), (japanese, translated) = (anchors(file.read_text(encoding='utf-8-sig')) for file in (page, other))
        if len(titles) != len(translated):
            found.append(f'docs/site/ja/{page.name}: has {len(translated)} headings, the English page {len(titles)}')
            continue
        found += [f"docs/site/ja/{page.name}: #{name} is at '{translated[at - 1] if at else 'the top'}', in the English page at '{titles[english[name] - 1] if english[name] else 'the top'}'"
                  for name, at in japanese.items() if english.get(name, at) != at]
    return found


def dead_anchors(repository: Path) -> list[str]:
    """One line for each link of the site to a section that the page does not have. The pages of the site are the only ones where a
    heading's own name ({#name}) counts, and there a name that begins with a digit does not: it needs <a id="...">."""
    found, site = [], repository / 'docs/site'
    texts = {page: page.read_text(encoding='utf-8-sig') for folder in (site, site / 'ja') for page in sorted(folder.glob('*.md'))}
    places = {page: set(anchors(text)[0]) for page, text in texts.items()}
    for page, text in texts.items():
        shown = page.relative_to(repository).as_posix()
        found += [f'{shown}: {{#{name}}} begins with a digit; write <a id="{name}"></a> above the heading' for name in re.findall(r'\{#(\d[^}]*)\}', _CODE.sub('', text))]
        for link in re.findall(r'\]\(([\w./-]*#[^\s)]+)\)', _CODE.sub('', text)):
            name, _, anchor = link.partition('#')
            other = (page.parent / name).resolve() if name else page
            known = places.get(other) if name else places[page]
            if known is not None and urllib.parse.unquote(anchor) not in known:
                found.append(f'{shown}: no section #{anchor} in {name or page.name}')
    return found


_MENU_TAG, _MENU_PATH = re.compile(r'<(/?)MenuItem\b([^>]*?)(/?)>', re.DOTALL), re.compile(r'\*\*(File|Edit|View|Window|Help|ファイル|編集|表示|ウィンドウ|ヘルプ) → ([^*→]+?)(?: →[^*]*)?\*\*')
# Menus of the game engines, not of our editor.
_ENGINE_MENUS = {'Window → LIBERA FX', 'Window → LIBERA FX Preview', 'Edit → Plugins'}


def other_code(repository: Path) -> list[str]:
    """One line for each code block of the site under <!-- code: path --> that is not in that file word for word: a test of the engine
    compiles the file, so the guide shows what works."""
    found, site = [], repository / 'docs/site'
    for page in sorted([*site.glob('*.md'), *(site / 'ja').glob('*.md')]):
        shown, text = page.relative_to(repository).as_posix(), page.read_text(encoding='utf-8-sig')
        for path, block in re.findall(r'<!-- code: (\S+) -->[ \t]*(?:\n```\w*\n(.*?)^```)?', text, re.DOTALL | re.MULTILINE):
            source = repository / path
            if not source.is_file():
                found.append(f'{shown}: no file {path}')
            elif not block or block not in source.read_text(encoding='utf-8-sig'):
                found.append(f'{shown}: the code block is not in {path} as it stands')
    return found


def read_translations(directory: Path, language: str, node_language: str | None = None) -> dict[str, str]:
    """Loads translations for one language and resolves [[key]] node references once in node_language (non-recursive)."""
    def catalog(lang: str) -> dict[str, str]:
        entries: dict[str, str] = {}
        for path in sorted(directory.glob(f'*.{lang}.json')):
            entries.update(json.loads(path.read_text(encoding='utf-8-sig')))
        return entries

    english = catalog('en')
    texts = english if language == 'en' else {**english, **catalog(language)}
    node_lang = node_language or language
    node_texts = texts if node_lang == language else (english if node_lang == 'en' else {**english, **catalog(node_lang)})
    return {
        key: (re.sub(r'\[\[([^\[\]\n]*?)\]\]', lambda match: node_texts.get(match.group(1), english.get(match.group(1), match.group(1))), value)
              if '[[' in value else value)
        for key, value in texts.items()
    }


def unknown_menus(repository: Path) -> list[str]:
    """The menu paths of the manual (**Window → Content**) that the editor's main menu does not have, in English or Japanese."""
    directory = repository / 'Editor/Assets/Translations'
    texts = [read_translations(directory, language) for language in ('en', 'ja')]
    plain = lambda text: re.sub(r'\(_\w\)|_|\.\.\.$|…$', '', text.strip()).casefold()
    known, open_menus = {item.casefold() for item in _ENGINE_MENUS}, []
    for closing, attributes, alone in _MENU_TAG.findall((repository / 'Editor/Views/Windows/MainWindow.axaml').read_text(encoding='utf-8')):
        if closing:
            open_menus.pop()
            continue
        header = re.search(r'Header="\{DynamicResource Text\.([^}]*)\}"', attributes)
        names = [plain(text.get(header[1], '')) if header else '' for text in texts]
        if len(open_menus) == 1:
            known |= {f'{menu} → {name}' for menu, name in zip(open_menus[0], names)}
        if not alone:
            open_menus.append(names)
    found = []
    for document in documents(repository):
        if 'docs/site/' not in document.as_posix() or 'releases' in document.parts:
            continue
        for menu, items in _MENU_PATH.findall(document.read_text(encoding='utf-8')):
            found += [f'{document.relative_to(repository).as_posix()}: the editor has no menu {menu} → {item}'
                      for item in items.split(' / ') if f'{menu.casefold()} → {plain(item)}' not in known]
    return found
