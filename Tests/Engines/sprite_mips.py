"""A sprite whose picture is much finer than the pixels shows the mean of it, on the built-in material too: it does not shimmer (#647, docs/design/sprite-materials.md).

The sheet of sprite_sheets.py is a checkerboard of white and black texels here, about five for each pixel."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

WIDTH, HEIGHT = 64, 32
CHECKERS = WIDTH, [(1, 1, 1, 1) if (x + y) % 2 else (0, 0, 0, 1) for y in range(HEIGHT) for x in range(WIDTH)]
SCENES = {side: Scene(f'particle-sprite/{side}-sequence.lfxp', textures={'/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas': CHECKERS}, mips=True,
                      view=View(3, (0, 0, -10), (0, 0, 0), (0, 1, 0), size=31), also=LIMITED if side == 'cpu' else ())
          .step(61 if side == 'gpu' else 1, rendered=True).picture('end') for side in ('cpu', 'gpu')}


def check(records: dict[str, Record]) -> None:
    for side, record in records.items():
        picture = record.pictures['end']
        lit = {(x, y): max(picture.pixel(x, y)) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .02}
        inside = [value for (x, y), value in lit.items() if all((x + a, y + b) in lit for a in (-1, 0, 1) for b in (-1, 0, 1))]
        must(len(inside) >= 4, f'{side}: the sprite is drawn: {len(lit)} pixels')
        must(max(inside) - min(inside) < .1, f'{side}: one grey everywhere, not the white and the black that a pixel happens to hit: from {min(inside):.2f} to {max(inside):.2f}')
