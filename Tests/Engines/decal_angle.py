"""A decal with a Max angle of 45 degrees covers a floor that it leans 20 degrees over and leaves out one that it leans 55 degrees over (#647, docs/site/decal-renderer.md).

The engines fade a decal towards its Max angle each in its own way, so between the two angles nothing is asked."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity': 'the decal shader of URP has its Angle Fade off; a shader of the project with Angle Fade follows Max angle (docs/site/engine-differences.md)', 'unreal': 'a decal of Unreal has no Max angle (docs/site/engine-differences.md)'}
# A Direct Draw leans with its owner; the GPU particle has the lean in its own axes.
SCENES = {f'{kind} {lean}': Scene('visual-check/decal-angle-cpu.lfxp' if kind == 'cpu' else f'visual-check/decal-angle-gpu-{lean}.lfxp',
                                  turn=lean if kind == 'cpu' else 0, about=(1, 0, 0), view=View(8, ground=True)).step(30, rendered=True).picture('end')
          for kind in ('cpu', 'gpu') for lean in (0, 20, 55)}


def check(records: dict[str, Record]) -> None:
    light = {name: max(record.pictures['end'].at((0, 0, 0))) for name, record in records.items()}
    for kind in ('cpu', 'gpu'):
        must(light[f'{kind} 0'] > .9 and light[f'{kind} 20'] > .5, f'{kind}: the decal covers the floor below it and one that is 20 degrees steep: {light}')
        must(light[f'{kind} 55'] < .02, f'{kind}: a floor that is 55 degrees steep has nothing of a decal with a Max angle of 45: {light}')
