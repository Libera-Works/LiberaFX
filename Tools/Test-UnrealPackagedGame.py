"""Checks what Tools/Check-UnrealPackagedGame.py and Check-UnrealPackagedSlots.py say about pictures, packages and answers, without an engine."""
import importlib.util
import shutil
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw

from liberatools import paths


def load(name: str):
    specification = importlib.util.spec_from_file_location(name.replace('-', '_'), paths.REPOSITORY / f'Tools/{name}.py')
    module = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(module)
    return module


packaged, packaged_slots = load('Check-UnrealPackagedGame'), load('Check-UnrealPackagedSlots')
failures: list[str] = []


def check(condition: bool, what: str) -> None:
    if not condition:
        failures.append(what)


def film(folder: Path, moving: set[int], size: int = 60) -> list[Path]:
    """Three pictures in which a square moves in the given cells; every cell has something that stands still."""
    taken = []
    for frame in range(3):
        picture = Image.new('RGB', (packaged.WIDTH, packaged.HEIGHT))
        draw = ImageDraw.Draw(picture)
        for index, (_, _, (left, top, _, _)) in enumerate(packaged.cells()):
            draw.rectangle((left + 5, top + 5, left + 40, top + 40), fill='grey')
            if index in moving:
                draw.rectangle((left + 60 + 80 * frame, top + 100, left + 60 + 80 * frame + size, top + 100 + size), fill='white')
        taken.append(folder / f'MovieFrame{frame}.png')
        picture.save(taken[-1])
    return taken


with tempfile.TemporaryDirectory() as name:
    folder = Path(name)
    every = {index for index, effect in enumerate(packaged.EFFECTS) if not effect.limited}
    all_move = packaged.movement(film(folder, every))
    check(packaged.compare({'Development': all_move, 'Shipping': all_move}) == [], f'Two equal games fail: {all_move}')
    one_still = packaged.movement(film(folder, every - {1}))
    said = packaged.compare({'Development': all_move, 'Shipping': one_still})
    check(len(said) == 1 and said[0].startswith('Shipping: nothing moves where ' + packaged.EFFECTS[1][0]), f'An effect that is missing in one game: {said}')
    unlimited = packaged.movement(film(folder, set(range(len(packaged.EFFECTS)))))
    said = packaged.compare({'Shipping': unlimited})
    check(len(said) == 1 and 'limits' in said[0], f'A game without the limits of its project: {said}')
    small = packaged.movement(film(folder, every, 20))
    check(len(packaged.compare({'Development': all_move, 'Shipping': small})) == len(every), 'A much smaller effect passes.')
    check(packaged.movement(film(folder, set())[:1]) == [0.0] * len(packaged.EFFECTS), 'One picture moves.')

staged = '\n'.join(f'LiberaPack\\{name.replace("/", chr(92))}\t2026-12-25' for name in packaged.NEEDED)
check(packaged.missing_files(staged) == [], 'Files that are in the package are missing.')
check(len(packaged.missing_files('')) == len(packaged.NEEDED), 'An empty package has the files.')
for configuration, program, good in (('Shipping', b'MZ', True), ('Shipping', b'MZ' + packaged.PREVIEW, False), ('Development', b'MZ', False), ('Development', packaged.PREVIEW, True)):
    check((packaged.live_preview_in(configuration, program) == []) == good, f'The live preview in a {configuration} game: {program!r}')
for configuration in ('Shipping', 'Development'):
    right = [said or 'waits for the editor' for said in packaged.SAID[configuration]]
    check(packaged.wrong_answers(configuration, [right]) == [], f'The right answers of a {configuration} game fail.')
    check(len(packaged.wrong_answers(configuration, [])) == 1, f'A {configuration} game without answers passes.')
    check(len(packaged.wrong_answers(configuration, [['no component', 'no component', 'no effect']])) == 3, f'A {configuration} game without its components passes.')
for effect in packaged.EFFECTS:
    check((paths.REPOSITORY / f'Editor/Assets/Samples/{effect.sample}.lfxproj').is_file(), f'There is no sample {effect.sample}.')

with tempfile.TemporaryDirectory() as name:
    for effect in packaged.EFFECTS:
        if effect.sorted:
            copy = Path(shutil.copy2(paths.REPOSITORY / f'Editor/Assets/Samples/{effect.sample}.lfxproj', name))
            packaged.sort_sprites(copy)
            check("sortMode: 'ViewDepth'" in copy.read_text(encoding='utf-8'), f'The sprites of {effect.sample} are not sorted.')

early, slot = 'loaded before the first level', f'slot {packaged_slots.SLOT}'
check(packaged_slots.wrong_with(f'{early}\n{slot}\nend\n') == [], 'A game with its slots fails.')
for answer, count, what in (('', 1, 'no answer'), (f'{early}\n{slot}\n', 1, 'half an answer'), ('slot Distortion\nend\n', 2, 'the default slots'), ('end\n', 2, 'no slots'),
                            (f'loaded late\n{slot}\nend\n', 1, 'an asset that is loaded late'), (f'{early}\nloaded late\n{slot}\nend\n', 1, 'an asset that is loaded twice')):
    check(len(packaged_slots.wrong_with(answer)) == count, f'Not refused: {what}.')

print('\n'.join(f'FAIL: {what}' for what in failures) or 'PASS: the check of the packaged Unreal game')
sys.exit(bool(failures))
