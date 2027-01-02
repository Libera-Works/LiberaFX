"""A model whose mesh has no material is drawn with a plain look, and the log says it once: CPU, GPU and Direct Draw (#647, docs/site/engine-integration.md).

The same cube with a material of the game says nothing."""
from liberatools.engine_tests import LIMITED, OK, Effect, Record, Scene, View, must

MESH = '/Game/FX/Bare'


def scene(renderer: str, shape: str) -> Scene:
    effect = Effect(f'material-parameters/bare-model-{renderer}.lfxp', meshes={MESH: shape}, plays=False)
    return (Scene(effect, view=View(2, (3, 2, -5), (0, 0, 0), (0, 1, 0)), also=() if renderer == 'gpu' else LIMITED)
            .play(answer='play').step(66, rendered=True).picture('drawn'))  # the first particle comes after one second


SCENES = {f'{renderer} {shape}': scene(renderer, shape) for renderer in ('cpu', 'direct', 'gpu') for shape in ('bare', 'cube')}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        picture = record.pictures['drawn']
        drawn = sum(max(picture.pixel(x, y)) > .02 for y in range(picture.size) for x in range(picture.size))
        told = sum(f"The model '{MESH}' has no material in slot 0" in text for text in record.told)
        if record.answers['play'] != OK or drawn < picture.size ** 2 / 50 or told != int(name.endswith('bare')):
            wrong.append(f'{name}: play answers {record.answers["play"]}, {drawn} pixels are drawn, the log says it {told} times: {record.told}')
    must(not wrong, '; '.join(wrong))
