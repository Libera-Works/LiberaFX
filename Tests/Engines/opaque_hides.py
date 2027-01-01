"""An opaque or masked Procedural Material hides the translucent things behind it, on every renderer: it writes its depth (#343, #647, docs/design/opaque-masked.md).

Green 0.5 stands before a large sprite that adds (1, 0.36, 0.03). What is green shows none of the sprite's red."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

GROUPS = {'cpu': ('cpu-sprite', 'cpu-model', 'cpu-metaball', 'direct-sprite', 'direct-model', 'direct-metaball', 'direct-ribbon'),
          'gpu': ('gpu-sprite', 'gpu-model', 'gpu-metaball', 'gpu-ribbon')}
PLACES = [(x, y) for y in (-1.5, 1.5) for x in (-4, -1.4, 1.4, 4)]
SCENES = {f'{group} {blend}': Scene(*(Effect(f'material-parameters/surface-{renderer}-{blend}.lfxp', position=(x, y, 0)) for renderer, (x, y) in zip(renderers, PLACES)),
                                    Effect('material-parameters/light-direct-sprite-additive.lfxp', position=(0, 1, 10), scale=(50, 50, 50)),
                                    view=View(14, (0, 1, -12), (0, 1, 0), (0, 1, 0), size=560, fov=60, sun=()), also=LIMITED if group == 'cpu' else ()
                                    ).step(90, rendered=True).picture('end')
          for group, renderers in GROUPS.items() for blend in ('opaque', 'masked')}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        for renderer, (x, y) in zip(GROUPS[name.split()[0]], PLACES):
            seen = [record.pictures['end'].at((x + a / 50, y + b / 50, 0)) for a in range(-50, 51) for b in range(-50, 90)]
            behind = sum(color[0] > .9 and color[1] < .75 for color in seen)
            green = sum(color[0] < .05 and .68 < color[1] < .78 for color in seen)
            through = sum(color[0] > .9 and color[1] > .8 for color in seen)   # 0.5 and 0.36 added
            if behind < 1000 or green < 20 or through > green / 10:
                wrong.append(f'{name}, {renderer}: {green} samples hide the sprite, it shows through {through}, and {behind} are beside')
    must(not wrong, '; '.join(wrong))
