"""A sprite shows the cells of its sheet one after the other, and a composition puts several at their place, size and turn (docs/design/sprite-materials.md).

The sheet has a red, a blue and a yellow cell. In the composition the yellow part is in front of the red one, and from the second key on of a blue
one. A GPU particle is born after a second. The Procedural Material of a third effect reads the cell that is shown."""
from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

WIDTH, HEIGHT = 64, 32
RED, BLUE, YELLOW, NONE = (1, 0, 0, 1), (0, 0, 1, 1), (1, 1, 0, 1), (0, 0, 0, 0)
SHEET = WIDTH, [(RED if y < 16 else NONE) if x < 24 else BLUE if x < 40 else YELLOW if y < 24 else NONE for y in range(HEIGHT) for x in range(WIDTH)]
# left, bottom, right and top of each part of the composition, in metres
PARTS = {'first': {'red': (-.15, -.1, .15, .1), 'yellow': (-.35, -.05, -.05, .25)}, 'later': {'blue': (-.1, -.2, .1, .2), 'yellow': (.125, -.25, .275, .05)}}
SCENES = {f'{side} {kind}': Scene(f'particle-sprite/{side}-{kind}.lfxp', textures={'/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas': SHEET},
                                  view=View(3, (0, 0, -10), (0, 0, 0), (0, 1, 0)), also=LIMITED if side == 'cpu' else ())
          .step(61 if side == 'gpu' else 1, rendered=True).picture('first').step(33, rendered=True).picture('later') for side in ('cpu', 'gpu') for kind in ('sequence', 'composition')}
SCENES['material'] = (Scene('pm/SpriteFlipbook.lfxp', view=View(4, (0, 0, -4), (0, 0, 0), (0, 1, 0)), also=LIMITED)
                     .step(30, rendered=True).picture('first').step(60, rendered=True).picture('later'))


def parts(picture: Picture) -> dict[str, list[tuple[int, int]]]:
    found = {'red': [], 'blue': [], 'yellow': []}
    for y in range(picture.size):
        for x in range(picture.size):
            red, green, blue = picture.pixel(x, y)
            name = 'blue' if blue > .6 and red < .4 else 'yellow' if min(red, green) > .6 and blue < .4 else 'red' if red > .6 and green < .4 else ''
            if name:
                found[name].append((x, y))
    return found


def check(records: dict[str, Record]) -> None:
    first, later = (records['material'].pictures[when].at((0, 0, 0)) for when in ('first', 'later'))
    must(first[0] > .05 and later[0] > first[0] + .15, f'the material reads the place of the cell in the sheet as red: {first}, then {later}')
    must(first[1] > .1 and abs(first[1] - later[1]) < .05, f'the material reads the number of cells as green: {first}, then {later}')
    for name, record in records.items():
        if name == 'material':
            continue
        seen = {when: parts(picture) for when, picture in record.pictures.items()}
        if name.endswith('sequence'):
            counts = {when: {color: len(pixels) for color, pixels in all_.items()} for when, all_ in seen.items()}
            must(all(sum(count.values()) > 20 for count in counts.values()), f'{name}: the sprite is drawn: {counts}')
            must(max(counts['first'], key=counts['first'].get) != max(counts['later'], key=counts['later'].get), f'{name}: another cell is shown later: {counts}')
            continue
        for when, wanted in PARTS.items():
            picture = record.pictures[when]
            for color, pixels in seen[when].items():
                if color not in wanted:
                    must(len(pixels) < 80, f'{name}, {when}: {color} is not shown, but has {len(pixels)} pixels')
                    continue
                must(pixels, f'{name}, {when}: {color} is not drawn')
                metre, middle = picture.view.metres / picture.size, picture.size / 2
                box = ((min(x for x, _ in pixels) - middle) * metre, (middle - max(y for _, y in pixels) - 1) * metre,
                       (max(x for x, _ in pixels) + 1 - middle) * metre, (middle - min(y for _, y in pixels)) * metre)
                must(all(abs(a - b) < .04 for a, b in zip(box, wanted[color])), f'{name}, {when}: {color} fills {[round(value, 3) for value in box]}, not {wanted[color]}')
