"""A decal of a mirrored owner shows its picture mirrored, as a model does (#647, docs/site/decal-renderer.md).

The material shows only the left half of its picture, which lies at the box's -X."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
SCENES = {name: Scene('visual-check/decal-glow-cpu-1.lfxp', halved=('/Game/LiberaTests/DecalGlow.DecalGlow',), scale=scale,
                      view=View(4, ground=True)).step(30, rendered=True).picture('end')
          for name, scale in (('as it is', (1, 1, 1)), ('mirrored', (-1, 1, 1)))}


def check(records: dict[str, Record]) -> None:
    sides = {name: tuple(max(record.pictures['end'].at((x, 0, 0))) > .1 for x in (-.5, .5)) for name, record in records.items()}
    wrong = {name: lit for name, lit in sides.items() if lit != ((False, True) if name.endswith('mirrored') else (True, False))}
    must(not wrong, f'the decal is lit at -X as it is and at +X when mirrored, but these are lit at (-X, +X): {wrong}')
