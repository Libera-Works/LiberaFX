"""A model that LIBERA FX makes itself is multiplied by the colours of its vertices: CPU, GPU and Direct Draw (#647, docs/site/procedural-resources.md).

The model is made of a mesh of the engine with two strips of the ground, on a white material. A mesh that is drawn as it is imported keeps its colours to
itself (#380: LiberaMaterialParameterTests and its counterparts)."""
from liberatools.engine_tests import Record, Scene, View, must

PAINTED = {'/Game/FX/Painted': 'painted'}
SEEN = View(1.2, (0, 3, 0), (0, 0, 0), (0, 0, 1))
SCENES = {name: Scene(f'material-parameters/painted-model-{name}.lfxp', meshes=PAINTED, view=SEEN, also=() if name == 'gpu' else ('godot.gl_compatibility',))  # the first particle comes after one second
          .step(66, rendered=True).picture('drawn') for name in ('cpu', 'direct', 'gpu')}
WANTED = {-.3: (.25, 0, 0), .3: (.5, .25, .75)}


def screen(light: tuple) -> tuple:
    return tuple(value * 12.92 if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055 for value in light)


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        picture = record.pictures['drawn']
        for x, light in WANTED.items():
            seen = picture.pixel(*(round(at) for at in picture.where((x, 0, 0))))
            if max(abs(a - b) for a, b in zip(seen, screen(light))) > .02:
                wrong.append(f'{name}: {tuple(round(value, 3) for value in seen)} instead of {tuple(round(value, 3) for value in screen(light))}')
    must(not wrong, '; '.join(wrong))
