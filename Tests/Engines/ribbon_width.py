"""A ribbon is as wide on the GPU as on the CPU, also with a Procedural Material, a Width Direction, a width of its own or a wire (#341, #378, #494, #517, #562).

White ribbons of Size 0.4 along +Y, measured in a picture one metre above the origin. The slant ones have a Width Direction that shows 0.6 of the width.
The ribbon of attributes-cpu takes its width and its white from custom attributes of red, wider particles.
The wired ones have a wire to Width, a sixth of the time in seconds, and one to Tint, half of the red."""
from liberatools.engine_tests import Record, Scene, View, must

METRES, SIDE = 4, 400
KINDS = {'cpu': .4, 'gpu-strip': .4, 'gpu-procedural': .4, 'slant-cpu': .24, 'slant-gpu-strip': .24, 'slant-gpu-procedural': .24, 'attributes-cpu': .4,
         'wired-cpu': .2, 'wired-gpu-strip': .2}   # metres
FRONT = View(METRES, (0, 1, -10), (0, 1, 0), (0, 1, 0), size=SIDE)
SCENES = {**{kind: Scene(f'topo/ribbon-width-{kind}.lfxp', view=FRONT).step(180, rendered=True).picture('end') for kind in KINDS},
          'material': Scene('topo/gpu-ribbon-procedural.lfxp', view=View(10, (0, 1, -10), (0, 1, 0), (0, 1, 0))).step(60, rendered=True).picture('end')}


def check(records: dict[str, Record]) -> None:
    cpu = 0
    for kind, wanted in KINDS.items():
        picture = records[kind].pictures['end']
        width = sum(picture.pixel(x, SIDE // 2)[0 if kind.startswith('wired') else 1] > .25 for x in range(SIDE)) * METRES / SIDE   # green: not that of the red particles
        cpu = width if kind.endswith('cpu') else cpu
        if kind.startswith('wired'):
            red, wanted_red = picture.pixel(SIDE // 2, SIDE // 2)[0], records['wired-cpu'].pictures['end'].pixel(SIDE // 2, SIDE // 2)[0]
            must(red < .9 and abs(red - wanted_red) < .03, f'{kind}: the red is {red:.2f} after the Tint, {wanted_red:.2f} on the CPU')
        must(abs(width - wanted) < .04 and abs(width - cpu) < .03, f'{kind}: {width:.3f} m wide, not {wanted}; on the CPU {cpu:.3f}')
    lit = sum(value > .1 for value in records['material'].pictures['end'].bright())
    must(lit > 50, f'the ribbon of a Procedural Material is drawn: {lit} pixels')
