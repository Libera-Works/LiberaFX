"""Writes the page of the bundled samples, English and Japanese, from Editor/Assets/Samples/Samples.json (#368).

    python Tools/Write-SampleGallery.py

Samples.json says what each sample shows and where the documentation explains it. What the sample is made of (CPU, GPU, no
particles) comes from the project file. The script writes the block between <!-- samples:begin --> and <!-- samples:end --> of
docs/site/samples.md and docs/site/ja/samples.md.

--check changes nothing and fails when a page is out of date, a sample has no entry, no text or no picture, a picture or an entry
belongs to no sample, or the pictures are larger than the limits below.

After a sample changed, was added or removed: correct Samples.json, play the sample with Tools/Write-SampleSheets.py, and take over
its picture (Pillow is needed for this alone). "picture" in Samples.json chooses one of the four moments.

    python Tools/Write-SampleSheets.py --names CpuFountain --converter <converter> --godot-exe <exe> --build-dir <build> --output <dir>
    python Tools/Write-SampleGallery.py --pictures <dir> --names CpuFountain
"""
import argparse
import json
import re
import sys
from pathlib import Path

from liberatools import engine_run, files, paths

LANGUAGES = {'en': '', 'ja': 'ja/'}
PICTURE_BYTES, ALL_BYTES = 40_000, 2_000_000   # of one picture, and of all together: they stay in the history of the repository
QUALITY = 82
CALL = re.compile(r"^\s*(?:(?:`[^`]*`|\w+) = )?(?:\w+\.)*(\w+)\(")   # the node that a line of a project makes
TEXT = re.compile(r"'(?:[^'\\]|\\.)*'")
ON_GPU = re.compile(r'[(,]\s*runsOn: \.Gpu\b')   # Particle is one card for both (#562); a card that runs on the CPU does not say so
FLUIDS = {'fluid2D', 'fluid3D'}
BEGIN, END = '<!-- samples:begin -->', '<!-- samples:end -->'
FUNCTION = {'en': 'Samples that show one function', 'ja': '機能を 1 つ見せるサンプル'}
FUNCTION_TEXT = {'en': 'These are plain on purpose: each is there to show how one function works.', 'ja': 'わざと飾りのない形にしています。機能の働きを 1 つずつ見るためのものです。'}
NO_PARTICLES = {'en': 'No particles', 'ja': '粒子なし'}


def data_file() -> Path:
    return paths.REPOSITORY / 'Editor/Assets/Samples/Samples.json'


def picture_folder() -> Path:
    return paths.REPOSITORY / 'docs/site/images/samples'


def page_file(language: str) -> Path:
    return paths.REPOSITORY / 'docs/site' / LANGUAGES[language] / 'samples.md'


def bundled() -> dict[str, Path]:
    return {file.stem: file for file in sorted((paths.REPOSITORY / 'Editor/Assets/Samples').glob('*.lfxproj'))}


def made_of(project: Path) -> list[str]:
    """CPU, GPU, both, or nothing for an effect without particles and fluids."""
    found = set()
    for graph in json.loads(project.read_text('utf-8-sig'))['graphs'].values():
        for line in graph['code']:
            if not (call := CALL.match(line)):
                continue
            if call[1] in FLUIDS or call[1] == 'particles' and ON_GPU.search(TEXT.sub("''", line)):
                found.add('GPU')
            elif call[1] == 'particles':
                found.add('CPU')
    return sorted(found)


def problems(kinds: list[dict], samples: dict[str, Path]) -> list[str]:
    """One line for each thing that is missing, too much or too large."""
    entries = [(name, entry) for kind in kinds for name, entry in kind['samples'].items()]
    named = [name for name, _ in entries]
    found = [f'{name}: is there twice in Samples.json' for name in sorted({name for name in named if named.count(name) > 1})]
    found += [f'{name}: has no entry in Samples.json' for name in samples if name not in named]
    pictures = {file.stem: file.stat().st_size for file in picture_folder().glob('*.jpg')}
    for name, entry in entries:
        if name not in samples:
            found.append(f'{name}: is in Samples.json, but there is no such sample')
            continue
        found += [f'{name}: has no text "{language}"' for language in LANGUAGES if not entry.get(language, '').strip()]
        found += [f'{name}: there is no page {page}.md' for page in entry.get('pages', []) if not (paths.REPOSITORY / f'docs/site/{page}.md').is_file()]
        if name not in pictures:
            found.append(f'{name}: has no picture {name}.jpg in docs/site/images/samples')
        elif pictures[name] > PICTURE_BYTES:
            found.append(f'{name}: its picture has {pictures[name]:,} bytes, more than {PICTURE_BYTES:,}')
    found += [f'{name}.jpg: is a picture of no sample' for name in sorted(pictures.keys() - samples.keys())]
    if (total := sum(pictures.values())) > ALL_BYTES:
        found.append(f'All pictures together have {total:,} bytes, more than {ALL_BYTES:,}')
    return found


def card(language: str, name: str, entry: dict, project: Path, titles: dict[str, str]) -> str:
    folder = '../' if LANGUAGES[language] else ''
    after = [' + '.join(made_of(project)) or NO_PARTICLES[language], *(f'[{titles[page]}]({page}.md)' for page in entry.get('pages', []))]
    return (f'<div class="doc-card" markdown="1">\n\n![{name}]({folder}images/samples/{name}.jpg){{: loading="lazy"}}\n\n{name}\n{{: .doc-card-title}}\n\n'
            f'{entry[language]}  \n{" · ".join(after)}\n{{: .doc-card-desc}}\n\n</div>')


def block(language: str, kinds: list[dict], samples: dict[str, Path]) -> str:
    navigation = json.loads((paths.REPOSITORY / 'docs/site/_data/navigation.json').read_text('utf-8'))
    titles = {item['path'].removesuffix('.html'): item[language] for group in navigation['groups'] for item in group['items']}

    def section(title: str, anchor: str, chosen: dict[str, dict], text: str = '') -> str:
        cards = '\n'.join(card(language, name, entry, samples[name], titles) for name, entry in chosen.items())
        return f'## {title} {{#{anchor}}}\n\n' + (f'{text}\n\n' if text else '') + f'<div class="doc-card-grid" markdown="1">\n{cards}\n</div>\n'
    sections = [section(kind[language], kind['id'], shown) for kind in kinds
                if (shown := {name: entry for name, entry in kind['samples'].items() if not entry.get('function')})]
    if plain := {name: entry for kind in kinds for name, entry in kind['samples'].items() if entry.get('function')}:
        sections.append(section(FUNCTION[language], 'function', plain, FUNCTION_TEXT[language]))
    return '\n'.join(sections)


def take_pictures(source: Path, kinds: list[dict], names: list[str]) -> None:
    """The chosen moment of each sample from the pictures of Write-SampleSheets.py, as small JPEG files."""
    from PIL import Image
    entries = {name: entry for kind in kinds for name, entry in kind['samples'].items()}
    if unknown := set(names) - entries.keys():
        raise engine_run.RunError(f'Samples.json has no {", ".join(sorted(unknown))}.')
    picture_folder().mkdir(parents=True, exist_ok=True)
    for name in names or entries:
        picture = source / 'pictures' / f'{name}_{entries[name].get("picture", 1)}.png'
        if not picture.is_file():
            raise engine_run.RunError(f'There is no {picture}.')
        with Image.open(picture) as image:
            image.convert('RGB').save(picture_folder() / f'{name}.jpg', quality=QUALITY, optimize=True, progressive=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true', help='change nothing; fail when something is missing or out of date')
    parser.add_argument('--pictures', type=files.full_path, help='an output folder of Write-SampleSheets.py to take the pictures from')
    parser.add_argument('--names', default='', help='with --pictures: only these samples, with commas between them')
    options = parser.parse_args()
    engine_run.open_output()
    kinds, samples = json.loads(data_file().read_text('utf-8'))['kinds'], bundled()
    try:
        if options.pictures and not options.check:
            take_pictures(options.pictures, kinds, engine_run.split_names(options.names) if options.names else [])
    except engine_run.RunError as error:
        print(error, file=sys.stderr)
        return 1
    if wrong := problems(kinds, samples):
        print('\n'.join(['The page of the samples is not complete:', *wrong]), file=sys.stderr)
        return 1
    stale = []
    for language in LANGUAGES:
        page = page_file(language)
        text = page.read_text('utf-8')
        before, _, rest = text.partition(BEGIN + '\n')
        _, end, after = rest.partition(END)
        if not end:
            print(f'{page}: {BEGIN} and {END} are not there', file=sys.stderr)
            return 1
        if (updated := f'{before}{BEGIN}\n{block(language, kinds, samples)}{END}{after}') != text:
            stale.append(page)
            if not options.check:
                page.write_text(updated, 'utf-8', newline='\n')
    if options.check and stale:
        print('Out of date (run python Tools/Write-SampleGallery.py): ' + ', '.join(map(str, stale)), file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
