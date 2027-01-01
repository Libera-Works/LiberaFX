"""An Engine Texture in a Procedural Material stands on a sprite as it was painted, top side up, in every engine (#647, docs/site/material-parameters.md#uv).

The picture has four parts: red and green above, blue and white below. It is a texture of the project, or a Render Texture that the engine has drawn.
A sheet of pictures is asked by sprite_sheets.py."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

PARTS = {'red': (1, 0, 0, 1), 'green': (0, 1, 0, 1), 'blue': (0, 0, 1, 1), 'white': (1, 1, 1, 1)}   # from the left, then from the top
SCENES = {name: Scene('material-parameters/light-direct-sprite-texture.lfxp', textures={'/Game/LiberaTests/T_Light': tuple(PARTS.values())}, painted=name == 'render texture',
                      view=View(3, (0, 0, -10), (0, 0, 0), (0, 1, 0), size=120), also=LIMITED).step(6, rendered=True).picture('end') for name in ('texture', 'render texture')}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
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
