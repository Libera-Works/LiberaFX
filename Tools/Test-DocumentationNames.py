#!/usr/bin/env python3
"""The guides, the skill for AI clients and the USAGE texts name only what the program has.

Two searches:
1. Names of code (libera_play, LiberaFxEffect.Spawn, FLiberaSomething) that no source file has.
2. Names that the last release had in the editor, its nodes, its AI tools and the plugins, and that are gone today. The commit of the last
   release stands at the end of its page in docs/site/releases. In a checkout without that commit this search is left out, and a line says so.

What it cannot see: a button that is gone while something else has the same name, a name outside **bold** and `code`, a name that was gone
before the last release, and a sentence that describes an old behaviour with names of today.

Usage: python Tools/Test-DocumentationNames.py [repository root]"""
import json
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

# The name: why a text may have it although no source does.
EXCEPTIONS = {
    'AnimationTree': "a node of Godot", 'CanvasGroup': "a component of Unity", 'OnApplicationQuit': "a call of Unity",
    'AS_Walk': "an animation of the reader's", 'AS_SwordCombo': "an animation of the reader's",
    'SetWindDirection': "a generated name of the reader's effect", 'SendLightning': "a generated name of the reader's effect",
    'set_wind_direction': "a generated name of the reader's effect", 'send_lightning': "a generated name of the reader's effect",
    'ImpactStarted': "a Signal of the reader's effect", 'BentRock': "a model of the reader's", 'LiberaExample': "a module in an example",
    'LIBERAFX_MCP_TOKEN': "a variable that the reader names",
    # Words that were also a label of their own in the last release.
    'Alive': "an attribute of points", 'Inspector': "the panel", 'Send': "the button of a Signal", '文字列': "a type of Carina",
}
SOURCE = re.compile(r'\.(cs|axaml|json|h|hpp|cpp|cc|gd|hlsl|glsl|lsl|ush|usf|shader|gdshaderinc|lfxgroup|py|cmake|uplugin|cfg|gdextension|csproj|ini|yml|ps1)$')
CODE = re.compile(r'[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)+|[A-Z][a-z]+(?:[A-Z][a-z0-9]+)+|[A-Za-z]+_\w+')
OWN = r'\b(?:libera_\w+|[UAFE]?Libera\w+)\b'
NAMED = re.compile(r'\*\*([^*\n]+)\*\*|`([^`\n]+)`|(' + OWN + ')')
TRIM = ' .…:：()'


def git(root, *arguments) -> str:
    ran = subprocess.run(['git', '-C', str(root), *arguments], capture_output=True)
    if ran.returncode and not (arguments[0] == 'grep' and ran.returncode == 1):  # grep: 1 is "found nothing"
        raise SystemExit(f'FAIL: git {" ".join(arguments[:3])}: {ran.stderr.decode("utf-8", "replace")}')
    return ran.stdout.decode('utf-8', 'replace')


def is_text(path: str) -> bool:
    """A guide, a page of the skill or a USAGE text. Release pages speak of their own version."""
    return (path.startswith(('docs/site/', 'Skills/')) and path.endswith('.md') and '/releases/' not in path and not path.endswith('release-notes.md')
            or path.endswith('USAGE.txt'))


def unknown_code(texts: dict, sources: str) -> dict:
    """The names of code in the texts that the sources have nowhere."""
    found, known = defaultdict(list), sources.lower()
    for place, name in names_in(texts, code=True):
        last = name.split('.')[-1].lower()
        if name.lower() not in known and last not in known:
            found[name].append(place)
    return found


def names_in(texts: dict, code: bool):
    for path, text in texts.items():
        fenced = False
        for number, line in enumerate(text.splitlines(), 1):
            fenced ^= line.lstrip().startswith('```')
            for bold, tick, own in NAMED.findall(line):
                name = (bold or tick or own).strip(TRIM)
                if code and (own or tick and not fenced and CODE.fullmatch(name)):
                    yield f'{path}:{number}', name
                elif not code:
                    yield f'{path}:{number}', name


def gone_names(texts: dict, gone: set) -> dict:
    """The names in the texts that stand in gone: whole, or as a part of a way such as File → Open."""
    found = defaultdict(list)
    for place, name in names_in(texts, code=False):
        for part in [name, *re.split(r'\s*(?:→|▸|/|=|,|:|：)\s*', name)]:
            if (part := part.strip(TRIM)) in gone:
                found[part].append(place)
                break
    return found


def offered(root, commit: str) -> set:
    """What the program of a commit calls its things: its translations, nodes, choices, AI tools and the plugins' own names."""
    names = set()

    def strings(value):
        if isinstance(value, dict):
            value = list(value.values())
        if isinstance(value, list):
            for entry in value:
                strings(entry)
        elif isinstance(value, str) and 2 < len(value) < 60:
            names.add(value.strip(TRIM))

    files = [path for path in git(root, 'ls-tree', '-r', '--name-only', commit, 'Editor/Assets').splitlines()
             if path.endswith('.json') and re.search(r'/(Translations|Nodes|Enums|Modules)/', path)]
    asked = subprocess.run(['git', '-C', str(root), 'cat-file', '--batch'], input='\n'.join(f'{commit}:{path}' for path in files).encode(), capture_output=True, check=True).stdout
    at = 0
    while at < len(asked):
        end = asked.index(b'\n', at)
        size = int(asked[at:end].split()[-1])
        strings(json.loads(asked[end + 1:end + 1 + size].decode('utf-8-sig')))
        at = end + 1 + size + 1
    names.update(re.findall(r'"([a-z]+_[a-z0-9_]+)"', git(root, 'grep', '-hE', '"[a-z]+_[a-z0-9_]+"', commit, '--', 'Editor/*.cs')))
    names.update(re.findall(OWN, git(root, 'grep', '-hi', 'libera', commit, '--', 'Plugins/*.h', 'Plugins/*.cs', 'Plugins/*.cpp', 'Plugins/*.hlsl', 'Plugins/*.gdshaderinc', 'Core/include/*')))
    return names


def last_release(root):
    """The version and commit of the newest release page."""
    pages = [path for path in Path(root, 'docs/site/releases').glob('*.md') if re.fullmatch(r'[\d.]+', path.stem)]
    page = max(pages, key=lambda path: [int(number) for number in path.stem.split('.')])
    return page.stem, re.findall(r'/commit/([0-9a-f]{40})', page.read_text('utf-8'))[-1]


def main() -> int:
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
    files = [path for path in git(root, '-c', 'core.quotepath=off', 'ls-files').splitlines() if Path(root, path).is_file()]
    texts = {path: Path(root, path).read_text('utf-8-sig') for path in files if is_text(path)}
    own = Path(__file__).name
    sources = '\n'.join(Path(root, path).read_text('utf-8-sig', 'replace') for path in files
                        if SOURCE.search(path) and not path.startswith(('docs/', 'Skills/', '.agents/')) and not path.endswith(own))
    wrong = {name: (places, 'no source file has it') for name, places in unknown_code(texts, sources).items()}
    version, commit = last_release(root)
    if subprocess.run(['git', '-C', str(root), 'cat-file', '-e', commit + '^{commit}'], capture_output=True).returncode:
        print(f'LEFT OUT: names that are gone since {version}. This checkout does not have its commit {commit[:10]}; git fetch --depth=1 origin {commit} brings it.')
    else:
        today = offered(root, 'HEAD')
        low = {name.lower() for name in today}
        gone = {name for name in offered(root, commit) if name.lower() not in low}
        for name, places in gone_names(texts, gone).items():
            wrong.setdefault(name, (places, f'the program of {version} had it, and today\'s does not'))
    wrong = {name: value for name, value in wrong.items() if name not in EXCEPTIONS}
    for name, (places, reason) in sorted(wrong.items()):
        print(f'  {name}: {reason}: {", ".join(places[:4])}{" ..." if len(places) > 4 else ""}')
    if wrong:
        print(f'FAIL: {len(wrong)} name(s) in the guides that the program does not have. Write the name of today, or take the sentence out.')
        return 1
    print(f'PASS: {len(texts)} texts name only what the program has')
    return 0


if __name__ == '__main__':
    sys.exit(main())
