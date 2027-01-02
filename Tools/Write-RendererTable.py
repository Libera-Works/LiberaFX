"""Write the two generated tables on the engine differences page: what each renderer can draw (#391), and what differs
between the engines whatever the renderer (#177).

The engine definitions (Editor/Assets/Engines/<engine>.json, "renderers") say what each renderer does with each feature of
Editor/Assets/Engines/EngineFeatures.json (docs/design/target-renderers.md). This script rewrites the block between

    <!-- renderer-table:begin -->
    <!-- renderer-table:end -->

in the English and Japanese page, and the engine-table block from docs/site/_data/engine-differences.json. In that file every
mark but "?" names the engine test that shows it, or says that it was only read in the code; the test must be in the engine's list. Run it after changing a definition or a text; --check fails when a page is out of date.
"""

import argparse
import json
import re
import sys
from pathlib import Path

from liberatools.doc_links import read_translations

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / 'Editor/Assets'
PAGES = {'en': ROOT / 'docs/site/engine-differences.md', 'ja': ROOT / 'docs/site/ja/engine-differences.md'}
ENGINES = ('unreal', 'unity', 'godot')
MARKS = {'yes': '✓', 'limited': '△', 'no': '✗', 'unknown': '?'}
HEAD = {'en': 'Feature', 'ja': '機能'}
LEVEL = {'en': 'LIBERA FX Feature Level (1 minimal, 2 reduced, 3 full)', 'ja': 'LIBERA FX の Feature Level（1 最小、2 控えめ、3 フル）'}
DIFFERENCES = ROOT / 'docs/site/_data/engine-differences.json'


def load(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def table(language, engines, features, texts):
    columns = [(engine, renderer) for engine in engines for renderer in engine['renderers']]
    lines = ['| ' + ' | '.join([HEAD[language]] + [f"{engine['displayName']} {renderer['name']}" for engine, renderer in columns]) + ' |',
             '| --- |' + ' :-: |' * len(columns),
             '| ' + ' | '.join([LEVEL[language]] + [str(renderer['featureLevel']) for _, renderer in columns]) + ' |']
    notes = []
    for feature in features:
        cells = [f"[{texts[feature['nameKey']]}]({feature['page']})"]
        for _, renderer in columns:
            support = renderer.get('features', {}).get(feature['id'], {'is': 'unknown'})
            cell = MARKS[support['is']] + ('\\*' if support.get('from') == 'code' else '')
            said = [texts.get(support['why'], support['why'])] if 'why' in support else []
            if support.get('then') == 'effectDoesNotStart':
                said.append(texts['EngineThen.effectDoesNotStart'])
            if said:
                note = ('' if language == 'ja' else ' ').join(said)
                if note not in notes:
                    notes.append(note)
                cell += f' ({notes.index(note) + 1})'
            cells.append(cell)
        lines.append('| ' + ' | '.join(cells) + ' |')
    return '\n'.join(lines + [''] + [f'{number}. {note}' for number, note in enumerate(notes, 1)]) + '\n'


def engine_tests():
    """The names of the engine tests that exist, as a check writes them."""
    unreal = '\n'.join(path.read_text(encoding='utf-8-sig') for path in (ROOT / 'Plugins/Unreal').rglob('*Tests.cpp'))
    return ({'shared:' + path.stem for path in (ROOT / 'Tests/Engines').glob('*.py')}   # played by all three (docs/design/engine-tests.md)
            | {'godot:' + name for name in load(ROOT / 'Plugins/Godot/Tests/smokes.json')['smokes']}
            | {'unity:' + name for name in load(ROOT / 'Plugins/Unity/Editor/Tests/verifications.json')['verifications']}
            | {'unreal:' + name for name in re.findall(r'"(Libera\.[\w.]+)"', unreal)})


def problems(rows, engines, tests):
    """One line for each mark that says more than is known."""
    found = []
    for row in rows:
        for engine in engines:
            support, where = row[engine], f"{row['en']}, {engine}"
            check = support.get('check', '')
            if support['is'] not in MARKS:
                found.append(f"{where}: {support['is']} is not one of {', '.join(MARKS)}")
            elif support['is'] == 'unknown':
                if len(support) > 1:
                    found.append(f'{where}: unknown has no check and no from')
            elif support.get('from') != 'code' and not check.startswith((engine.lower() + ':', 'shared:')):
                found.append(f'{where}: name the test of {engine} that shows it (check), or say "from": "code"')
            elif check and check not in tests:
                found.append(f'{where}: there is no test {check}')
        if all(row[engine]['is'] == 'yes' for engine in engines):
            found.append(f"{row['en']}: works in every engine, so it is no difference")
    return found


def differences(language, engines, rows):
    lines = ['| ' + ' | '.join([HEAD[language], *engines]) + ' |', '| --- |' + ' :---: |' * len(engines)]
    for row in rows:
        marks = [MARKS[row[engine]['is']] + ('\\*' if row[engine].get('from') == 'code' else '') for engine in engines]
        lines.append('| ' + ' | '.join([row[language], *marks]) + ' |')
    return '\n'.join(lines) + '\n'


def replace(text, name, block, page):
    updated, found = re.subn(rf'(<!-- {name}:begin -->\n).*?(<!-- {name}:end -->)', lambda match: f'{match[1]}\n{block.strip()}\n\n{match[2]}', text, flags=re.S)
    if found != 1:
        raise SystemExit(f'{page}: needs one {name} block')
    return updated


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='Fail when a page is out of date instead of writing it.')
    check = parser.parse_args().check
    engines = [load(ASSETS / 'Engines' / f'{name}.json') for name in ENGINES]
    features = load(ASSETS / 'Engines/EngineFeatures.json')['features']
    names = [engine['id'] for engine in engines]
    rows = load(DIFFERENCES)['rows']
    if wrong := problems(rows, names, engine_tests()):
        print('\n'.join([f'{DIFFERENCES}:', *wrong]), file=sys.stderr)
        return 1
    stale = []
    for language, page in PAGES.items():
        text = page.read_text(encoding='utf-8')
        block = table(language, engines, features, read_translations(ASSETS / 'Translations', language))
        updated = replace(text, 'renderer-table', block, page)
        updated = replace(updated, 'engine-table', differences(language, names, rows), page)
        if updated != text:
            stale.append(page)
            if not check:
                page.write_text(updated, encoding='utf-8', newline='\n')
    if check and stale:
        print('Out of date (run python Tools/Write-RendererTable.py): ' + ', '.join(map(str, stale)), file=sys.stderr)
        return 1
    print(('Checked' if check else 'Wrote') + ' the engine and renderer tables in English and Japanese.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
