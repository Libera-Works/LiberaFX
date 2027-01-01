"""Metaballs of the CPU, of the GPU and of a Direct Draw are one closed surface with the same light in every engine, and Stop takes it away (docs/design/metaball-renderer.md).

The samples CpuMetaball, GpuMetaball and DirectMetaball, and one surface that two renderers share. Without a material a surface is 0.3 + 0.7 x how much it
faces the camera of its colour, on all sides alike, whatever the sun does (#647). One that is wound the wrong way shows its inside, which is dark in the middle.
In the frame that a GPU particle is born in, the surface has it already."""
from liberatools.engine_tests import LIMITED, Effect, Picture, Record, Scene, View, must

SCENES = {name: Scene(f'metaball/{name}-metaball.lfxp', view=View(3, (0, .1, -10), (0, .1, 0), (0, 1, 0), size=240), also=() if name == 'gpu' else LIMITED)
          .step(75, rendered=True).picture('playing').stop().step(6, rendered=True).picture('stopped') for name in ('cpu', 'gpu', 'direct', 'shared')}
BIRTHS = [str(frame) for frame in range(15, 90, 15)]   # eight are born a second
SCENES['born'] = Scene(Effect('metaball/gpu-metaball.lfxp', gpu={'droplets': 32}), view=View(3, (0, .1, -10), (0, .1, 0), (0, 1, 0), size=240, sun=(0, -.2, 1)))
for name in BIRTHS:
    SCENES['born'].step(15, rendered=True).read(name).picture(name)


def pixels(picture: Picture) -> list[tuple[int, int]]:
    return [(x, y) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .04]


def light(picture: Picture) -> tuple[float, list[float]]:
    """How bright a ball is in its middle, and the part of it that is left 0.8 of the way to its left, right, upper and lower edge."""
    seen = pixels(picture)
    (left, right), (top, bottom) = ((min(at[axis] for at in seen), max(at[axis] for at in seen)) for axis in (0, 1))
    x, y, wide, high = (left + right) / 2, (top + bottom) / 2, (right - left + 1) / 2, (bottom - top + 1) / 2
    bright = lambda across, down: max(picture.pixel(round(x + across * wide), round(y + down * high))) ** 2.2
    return bright(0, 0), [bright(*way) / bright(0, 0) for way in ((-.8, 0), (.8, 0), (0, -.8), (0, .8))]


def check(records: dict[str, Record]) -> None:
    for name in BIRTHS if 'born' in records else ():
        picture, droplets = records['born'].pictures[name], records['born'][name].gpu['droplets']
        must(len(droplets) == int(name) * 8 // 60, f'frame {name}: {len(droplets)} droplets')
        missing = [key for key, droplet in droplets.items() if max(picture.at(droplet.position)) < .04]
        must(not missing, f'frame {name}: the surface goes around every droplet, but not around {missing} of {sorted(droplets)}')
    for name, record in records.items():
        if name == 'born':
            continue
        count = len(pixels(record.pictures['playing']))
        must(count > 200, f'{name}: the surface is drawn: {count} pixels')
        if name == 'direct':   # one ball
            middle, edges = light(record.pictures['playing'])
            must(all(abs(edge - .72) < .08 for edge in edges), f'{name}: {middle:.2f} bright in the middle, and of that is left .3 + .7 x .6 = .72 near each edge: {edges}')
        rest = len(pixels(record.pictures['stopped']))
        must(rest == 0, f'{name}: after Stop {rest} pixels are still there')
