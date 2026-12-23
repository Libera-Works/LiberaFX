"""Write the generated table "what each renderer can draw" on the engine differences page (#391).

The engine definitions (Editor/Assets/Engines/<engine>.json, "renderers") say what each renderer does with each feature of
Editor/Assets/Engines/EngineFeatures.json (docs/design/target-renderers.md). This script rewrites the block between

    <!-- renderer-table:begin -->
    <!-- renderer-table:end -->

in the English and Japanese page. Run it after changing a definition or a text; --check fails when a page is out of date.
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ASSETS = ROOT / 'Editor/Assets'
PAGES = {'en': ROOT / 'docs/site/engine-differences.md', 'ja': ROOT / 'docs/site/ja/engine-differences.md'}
ENGINES = ('unreal', 'unity', 'godot')
MARKS = {'yes': '✓', 'limited': '△', 'no': '✗', 'unknown': '?'}
HEAD = {'en': 'Feature', 'ja': '機能'}
BLOCK = re.compile(r'(<!-- renderer-table:begin -->\n).*?(<!-- renderer-table:end -->)', re.S)


def load(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def table(language, engines, features, texts):
    columns = [(engine, renderer) for engine in engines for renderer in engine['renderers']]
    lines = ['| ' + ' | '.join([HEAD[language]] + [f"{engine['displayName']} {renderer['name']}" for engine, renderer in columns]) + ' |',
             '| --- |' + ' :-: |' * len(columns)]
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='Fail when a page is out of date instead of writing it.')
    check = parser.parse_args().check
    engines = [load(ASSETS / 'Engines' / f'{name}.json') for name in ENGINES]
    features = load(ASSETS / 'Engines/EngineFeatures.json')['features']
    stale = []
    for language, page in PAGES.items():
        text = page.read_text(encoding='utf-8')
        block = table(language, engines, features, load(ASSETS / 'Translations' / f'EngineFeature.{language}.json'))
        updated, found = BLOCK.subn(lambda match: match.group(1) + block + match.group(2), text)
        if found != 1:
            raise SystemExit(f'{page}: needs one renderer-table block')
        if updated != text:
            stale.append(page)
            if not check:
                page.write_text(updated, encoding='utf-8', newline='\n')
    if check and stale:
        print('Out of date (run python Tools/Write-RendererTable.py): ' + ', '.join(map(str, stale)), file=sys.stderr)
        return 1
    print(('Checked' if check else 'Wrote') + ' the renderer table in English and Japanese.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
