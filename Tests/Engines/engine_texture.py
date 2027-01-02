"""An Engine Texture in a Procedural Material stands on a sprite as it was painted, top side up, in every engine (#647, docs/site/material-parameters.md#uv).

The picture has four parts: red and green above, blue and white below. It is a texture of the project, or a Render Texture that the engine has drawn.
A sheet of pictures is asked by sprite_sheets.py.

#423: with Edge on Stop no corner of it has a colour of the other side, neither large nor as small as its mipmaps are; with Repeat each has. And
as a normal map it gives the numbers that are in it, red and green, with the blue that they leave."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

PARTS = {'red': (1, 0, 0, 1), 'green': (0, 1, 0, 1), 'blue': (0, 0, 1, 1), 'white': (1, 1, 1, 1)}   # from the left, then from the top
NORMALS = {'towards U': (.8, .5), 'towards V': (.5, .8), 'against U': (.2, .5), 'against V': (.5, .2)}


def _flat(parts: list) -> tuple:
    """The four parts, each 32 texels wide, so that a pixel in the middle of one has nothing of the others."""
    return 64, [parts[row // 32 * 2 + column // 32] for row in range(64) for column in range(64)]


def _scene(name: str, texels: tuple, metres: float = 3, asset: str = 'T_Light', **how) -> Scene:
    return Scene(f'material-parameters/light-direct-sprite-texture{name}.lfxp', textures={'/Game/LiberaTests/' + asset: texels},
                 view=View(metres, (0, 0, -10), (0, 0, 0), (0, 1, 0), size=120), also=LIMITED, **how).step(6, rendered=True).picture('end')


SCENES = {
    'texture': _scene('', tuple(PARTS.values())), 'render texture': _scene('', tuple(PARTS.values()), painted=True),
    'repeat': _scene('', tuple(PARTS.values())), 'stop': _scene('-stop', tuple(PARTS.values())),
    'small': _scene('-small', _flat(list(PARTS.values())), 9, 'T_Small', mips=True),
    'normal': _scene('-normal', _flat([(*way, 0, 1) for way in NORMALS.values()]), asset='T_Normal', numbers=True),
    'normal up': _scene('-normal-up', _flat([(*way, 0, 1) for way in NORMALS.values()]), asset='T_Normal', numbers=True)}


def _lit(name: str, picture) -> tuple[int, int, int, int]:
    """The sides of the sprite: left, right, top and bottom."""
    lit = [(x, y) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .05]
    must(len(lit) > 100, f'{name}: the sprite is drawn: {len(lit)} pixels')
    return min(x for x, _ in lit), max(x for x, _ in lit), min(y for _, y in lit), max(y for _, y in lit)


def _corners(name: str, record: Record) -> None:
    picture = record.pictures['end']
    left, right, top, bottom = _lit(name, picture)
    for (part, wanted), (x, y) in zip(PARTS.items(), ((left, top), (right, top), (left, bottom), (right, bottom))):
        color = picture.pixel(x, y)
        foreign = max([value for value, want in zip(color, wanted) if not want], default=0)
        if name == 'repeat':
            must(part == 'white' or foreign > .1, f'{name}: the {part} corner has colour of the other side: {color}')
        else:
            must(foreign < .03 and min(value for value, want in zip(color, wanted) if want) > .4, f'{name}: the {part} corner is {part} alone, not {color}')


def _normals(name: str, record: Record) -> None:
    picture = record.pictures['end']
    left, right, top, bottom = _lit(name, picture)
    for index, (way, (red, green)) in enumerate(NORMALS.items()):
        color = picture.pixel(left + (right - left) * (index % 2 * 2 + 1) // 4, top + (bottom - top) * (index // 2 * 2 + 1) // 4)
        wanted = [1.055 * (value / 2) ** (1 / 2.4) - .055 for value in (red, 1 - green if name == 'normal up' else green, .9)]   # half of white, on the screen
        must(all(abs(value - want) < .03 for value, want in zip(color, wanted)), f'{name}: {way} is {wanted}, not {color}')


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        if name in ('repeat', 'stop', 'small'):
            _corners(name, record)
        if name in ('normal', 'normal up'):
            _normals(name, record)
        if name not in ('texture', 'render texture'):
            continue
        picture = record.pictures['end']
        lit = [(x, y) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .2]
        must(len(lit) > 400, f'{name}: the sprite is drawn: {len(lit)} pixels')
        left, right, top, bottom = min(x for x, _ in lit), max(x for x, _ in lit), min(y for _, y in lit), max(y for _, y in lit)
        seen = []
        for down in (1, 3):
            for along in (1, 3):
                color = picture.pixel(left + (right - left) * along // 4, top + (bottom - top) * down // 4)
                seen.append(next((part for part, wanted in PARTS.items() if all((value > .5) == (want > .5) for value, want in zip(color, wanted))), str(color)))
        must(seen == list(PARTS), f'{name}: from the left and from the top the picture is {list(PARTS)}, not {seen}')
