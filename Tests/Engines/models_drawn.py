"""Models are drawn with the mesh, the material and the values of their node: CPU, GPU and Direct Draw (#122, #181, docs/site/engine-models.md).

The samples Cube (its Engine Material shows Color) and MaterialPulse (Color moves from white to blue); a GPU model whose Color is
(the part of the time after the full second, 0.25, 0.5); the boxes of a Procedural Model on GPU particles."""
from collections import Counter

from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

CUBE = {name: 'cube' for name in ('/Engine/BasicShapes/Cube.Cube', '/Game/LiberaFxSamples/Cube.Cube')}
COLORED = 'builtin:unlit-color', '/Game/LiberaFxMaterialSample/PulseMaterial.PulseMaterial'
FILES = {'cube': 'model-draw/Cube.lfxp', 'pulse': 'model-material/MaterialPulse.lfxp', 'driven': 'driven-gpu-model.lfxp', 'procedural': 'gpu-procedural-model.lfxp'}
SCENES = {name: Scene(file, meshes=CUBE, colored=COLORED, view=View(4, (3, 2, -5), (0, 0, 0), (0, 1, 0)), also=() if name in ('driven', 'procedural') else LIMITED)
          .step(6, rendered=True).picture('first').step(60, rendered=True).picture('second').step(224, rendered=True).picture('third')
          .stop().step(4, rendered=True).picture('stopped') for name, file in FILES.items()}
YELLOW = 1, .7, .2   # of the GPU particles


def screen(light: tuple) -> tuple:
    return tuple(round(255 * (value * 12.92 if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055)) for value in light)


def model(picture: Picture) -> tuple[tuple, int]:
    """Its colour, and how many pixels have it or one beside it."""
    count = Counter(tuple(round(value * 255) for value in picture.pixel(x, y)) for y in range(picture.size) for x in range(picture.size))
    del count[0, 0, 0]
    if not count:
        return (0, 0, 0), 0
    most = count.most_common(1)[0][0]
    return most, sum(number for color, number in count.items() if near(color, most, 2))


def near(a: tuple, b: tuple, most: int = 3) -> bool:
    return max(abs(x - y) for x, y in zip(a, b)) <= most


def check(records: dict[str, Record]) -> None:
    seen = {name: {when: model(picture) for when, picture in record.pictures.items()} for name, record in records.items()}
    for name, colors in seen.items():
        must(all(colors[when][1] > 2000 for when in ('first', 'second')) and colors['stopped'][1] == 0, f'{name}: it is drawn, and gone after Stop: {colors}')
    must(all(near(seen['cube'][when][0], (108, 211, 255)) for when in ('first', 'second')), f'the cube has the Color of its node: {seen["cube"]}')
    first, second = (seen['pulse'][when][0] for when in ('first', 'second'))
    must(near(first, (254, 254, 255)) and near(second, (174, 174, 255)), f'the Color of the pulse goes from white to blue: {seen["pulse"]}')
    if 'driven' not in seen:
        return
    for when, time in (('first', .1), ('second', 1.1), ('third', 290 / 60)):
        # the material of ours in Unity shows the particle's colour, too
        wanted = screen(tuple(value * (tint if records['driven'].engine == 'unity' else 1) for value, tint in zip((time % 1, .25, .5), YELLOW)))
        must(near(seen['driven'][when][0], wanted, 8), f'{time} s: the Color of the GPU model is {wanted}: {seen["driven"]}')
    must(near(seen['procedural']['first'][0], (255, 218, 124)), f'the Procedural Model has the colour of its particles: {seen["procedural"]}')
