"""A ribbon of the GPU is as wide as one of the CPU, with its built-in look and with a Procedural Material (#181, #378, #494, #517).

White ribbons of Size 0.4 along +Y. The slant ones have a Width Direction that shows 0.6 of the width; 'attributes' takes its width and its white from
attributes of red, wider particles.

With an Engine Material the strips are a mesh of 65,536 quads at most: an effect that can have more says so once. A Procedural Material draws them all: 'long' has
128,000, four metres from the youngest particle to the oldest (#647). Unreal still has the mesh there and says so too (docs/design/plain-material.md §9)."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

KINDS = {'cpu': .4, 'gpu-strip': .4, 'gpu-procedural': .4, 'slant-cpu': .24, 'slant-gpu-strip': .24, 'slant-gpu-procedural': .24, 'attributes-cpu': .4}
FRONT = {'eye': (0, 1, -10), 'at': (0, 1, 0), 'up': (0, 1, 0)}
SCENES = {kind: Scene(f'topo/ribbon-width-{kind}.lfxp', view=View(4, **FRONT, size=400), also=LIMITED if kind.endswith('cpu') else ()).step(180, rendered=True).picture('end') for kind in KINDS}
SCENES['procedural'] = Scene('topo/gpu-ribbon-procedural.lfxp', view=View(10, **FRONT)).step(60, rendered=True).picture('end')
SCENES |= {name: Scene(f'topo/{name}.lfxp', view=View(10, **FRONT), colored=('/Game/LiberaTests/M_RibbonSurface',)).step(60, rendered=True).picture('end')
           for name in ('gpu-ribbon-engine', 'gpu-ribbon-engine-long')}

SCENES['long'] = Scene('material-parameters/long-gpu-chain.lfxp', view=View(5, (0, 2, -10), (0, 2, 0), (0, 1, 0), size=400)).step(300, rendered=True).picture('end')


def check(records: dict[str, Record]) -> None:
    for name, times in (('gpu-ribbon-engine', 0), ('gpu-ribbon-engine-long', 1), ('long', 0)):
        if name not in records:
            continue   # of the CPU ribbons only
        if name == 'long' and records[name].engine == 'unreal':
            times = 1
        told = [text for text in records[name].told if 'gpu-ribbon-mesh' in text]
        must(len(told) == times, f'{name}: the log says {times} times that a ribbon has more quads than its mesh: {records[name].told}')
    for kind, record in records.items():
        picture = record.pictures['end']
        if kind == 'procedural' or kind.startswith('gpu-ribbon-engine'):
            lit = sum(value > .12 for value in picture.bright())
            must(lit > 50, f'{kind}: the ribbon with a material is drawn: {lit} pixels')
            continue
        if kind == 'long':
            lit = [picture.pixel(picture.size // 2, y)[1] > .25 for y in range(picture.size)]
            wanted = .4 if record.engine == 'unreal' else .76
            must(sum(lit) > wanted * picture.size, f'the ribbon is drawn from its first quad to its last, 4 of 5 m: {sum(lit)} of {picture.size} rows')
            continue
        row = [picture.pixel(x, picture.size // 2)[1] > .25 for x in range(picture.size)]
        width = sum(row) * picture.view.metres / picture.size
        must(abs(width - KINDS[kind]) < .03, f'{kind}: the ribbon is {width:.3f} m wide, not {KINDS[kind]}')
