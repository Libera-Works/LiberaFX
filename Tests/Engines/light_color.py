"""The colours of an effect are linear light, and every draw shows the same colour of it on the screen (#421, docs/site/engine-differences.md).

One light, (1, 0.36, 0.03), through every renderer, with a Procedural Material of each blend and with none; four times that light, and half of it from
a texture. Each effect stands in a column of its own, 2 m wide."""
from collections import Counter

from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

LIGHT = (1, .36, .03)
CPU = {'direct-sprite': 1, 'direct-sprite-additive': 1, 'direct-sprite-opaque': 1, 'direct-sprite-masked': 1, 'direct-sprite-bright': 4, 'direct-sprite-default': 1,
       'direct-sprite-texture': .5, 'direct-model': 1, 'direct-ribbon': 1, 'direct-ribbon-default': 1, 'direct-metaball': 1}   # how much of the light
GPU = {f'gpu-{renderer}': 1 for renderer in ('sprite', 'model', 'ribbon', 'metaball')}
PIXELS = 20   # for a metre


def screen(light: float) -> float:
    light = min(light, 1)
    return light * 12.92 if light <= .0031308 else 1.055 * light ** (1 / 2.4) - .055


def scene(names: dict[str, float], also: tuple) -> Scene:
    texels = ((*LIGHT, 1),) * 4
    effects = [Effect(f'material-parameters/light-{name}.lfxp', position=(2 * index - len(names) + 1, 0, 0), textures={'/Game/LiberaTests/T_Light': texels} if name.endswith('texture') else None)
               for index, name in enumerate(names)]
    # A GPU particle is born every second.
    return Scene(*effects, view=View(2 * len(names), (0, 0, -10), (0, 0, 0), (0, 1, 0), size=2 * len(names) * PIXELS), also=also).step(80, rendered=True).picture('light')


SCENES = {'CPU': scene(CPU, LIMITED), 'GPU': scene(GPU, ())}


def check(records: dict[str, Record]) -> None:
    for part, names in (('CPU', CPU), ('GPU', GPU)):
        if part not in records:
            continue
        picture = records[part].pictures['light']
        for column, (name, much) in enumerate(names.items()):
            seen = Counter(picture.pixel(x, y) for y in range(picture.size) for x in range(column * 2 * PIXELS, (column + 1) * 2 * PIXELS))
            shown = next((color for color, _ in seen.most_common() if color[0] > .2), (0, 0, 0))   # the most frequent colour that is not the background
            wanted = tuple(screen(value * much) for value in LIGHT)
            must(max(abs(a - b) for a, b in zip(shown, wanted)) < 3.5 / 255, f'{name} shows {[round(value * 255) for value in shown]}, not {[round(value * 255) for value in wanted]}')
