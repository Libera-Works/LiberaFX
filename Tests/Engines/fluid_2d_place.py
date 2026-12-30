"""The plane of a Fluid 2D stands where its Draw Matrix puts it and the right way round, by itself and as the material of a sprite (#435, #428, docs/site/fluid-2d.md).

Tests/Fluid2DPlaceFixtures.cs writes the effects and place.txt, which says for each picture which points are water (wet) and which are
not (dry), where a source has changed it (moved), and which are lighter than others. In material-off the quality tier switches the fluid off and on."""
from liberatools.engine_tests import Picture, Record, Scene, View, must

UP, LIST = (0, 1, 0), 'f2d/place.txt'
HERE = (.5, .4, .3)
SLANT, NEAR = View(4, (-1.5, 2.6, -4), HERE, UP, size=480, fov=40), View(4, (-.51361, 1.07252, -1.76889), HERE, UP, size=480, fov=50)
FLAT, ONE, TWO = View(3, NEAR.eye, HERE, UP, size=480), View(1.2, (1, 2, -2), (1, 2, 3), UP, size=480), View(2.4, (1.6, 2, -2), (1.6, 2, 3), UP, size=480)
OFF, ON = 0, 2


def play(file: str, frames: int, view: View, *tiers: tuple[int, int]) -> Scene:
    """tiers: the first is what it starts with, the others a tier and so many frames with it; each ends with a picture."""
    scene = Scene(f'f2d/{file}.lfxp', view=view).fact('list', LIST).tier(tiers[0][0] if tiers else ON).step(frames, rendered=True).picture('0')
    for number, (tier, more) in enumerate(tiers[1:], 1):
        scene.tier(tier).step(more, rendered=True).picture(str(number))
    return scene


SCENES = {'place-water': play('place-water', 10, SLANT), 'place-flat': play('place-flat', 6, SLANT), 'place-flat-source': play('place-flat-source', 6, SLANT),
          'place-flat-light': play('place-flat', 6, NEAR), 'place-flat-orthographic': play('place-flat', 6, FLAT), 'place-flat-over': play('place-flat-over', 6, FLAT),
          **{f'material-{name}': play(f'material-{name}', frames, ONE) for name, frames in
             (('right', 12), ('left', 12), ('up', 12), ('down', 12), ('still', 1), ('no-dye', 1), ('dye', 6), ('color', 6))},
          'material-off': play('material-off', 12, ONE, (OFF, 0), (ON, 12), (OFF, 2), (ON, 1), (ON, 11)),
          'material-dye-off': play('material-dye-off', 12, ONE, (OFF, 0), (ON, 12)),
          'material-two': play('material-two', 12, TWO), 'material-group': play('material-group', 12, TWO)}


def light(picture: Picture, place: tuple) -> tuple:
    return tuple(value / 12.92 if value <= .04045 else ((value + .055) / 1.055) ** 2.4 for value in picture.at(place))


def points(text: str) -> dict[str, list[tuple[str, str, list[float]]]]:
    """For each scene: which of its pictures, what is said of it, and the numbers."""
    found, name, number = {}, '', 0
    for line in text.splitlines():
        word, *rest = line.split() or ['']
        if word == 'picture':
            name, number = rest[0], 0
        elif word == 'tier' and int(rest[1]):
            number += 1
        elif word in ('wet', 'dry', 'moved', 'brighter', 'even', 'dim'):
            found.setdefault(name, []).append((str(number), word, [float(value) for value in rest]))
    return found


def check(records: dict[str, Record]) -> None:
    wrong, asked = [], points(next(iter(records.values())).facts['list'])
    asked = {name: lines for name, lines in asked.items() if not name.startswith('lit-')}   # Tests/Engines/fluid_3d_light.py asks these
    must(set(asked) == set(records), f'the list has points for the scenes {sorted(asked)}')
    for name, lines in asked.items():
        for number, word, numbers in lines:
            picture = records[name].pictures[number]
            first, others = tuple(numbers[:3]), [tuple(numbers[at:at + 3]) for at in range(3, len(numbers) - 2, 3)]
            seen = light(picture, first)
            shown, beside = seen[0] + seen[1], [sum(light(picture, other)[:2]) for other in others]
            if word == 'moved':
                before, change = records['place-flat'].pictures['0'], {}
                for y in range(picture.size):
                    for x in range(picture.size):
                        if (apart := sum(abs(a - b) for a, b in zip(picture.pixel(x, y), before.pixel(x, y)))) > .05:
                            change[x, y] = apart
                weight = sum(change.values())
                middle = [sum(place[axis] * value for place, value in change.items()) / max(weight, 1e-9) for axis in (0, 1)]
                away = [sum((a - b) ** 2 for a, b in zip(middle, picture.where(place))) for place in (first, *others)]
                right = weight > 0 and away[0] == min(away)
            else:
                right = {'wet': max(seen) > .1, 'dry': max(seen) < .02, 'brighter': shown > .05 and all(shown > 1.2 * other for other in beside),
                         'even': shown > .05 and all(abs(other - shown) < .1 * shown for other in beside), 'dim': shown < numbers[-1]}[word]
            if not right:
                wrong.append(f'{name} {number}: {first} is not {word}: {[round(value, 3) for value in seen]}, others {[round(value, 3) for value in beside]}')
    must(not wrong, f'{len(wrong)} wrong: ' + '; '.join(wrong[:8]))
