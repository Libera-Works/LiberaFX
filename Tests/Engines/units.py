"""A Field in metres is read in metres, and particles stand where a scaled owner puts them, on the CPU and on the GPU (#162, docs/design/units.md).

The owner is scaled by 2 and goes 1 m/s along x from 2 m on. After 60 frames the Color of each Probe particle is what Core reads there. The two are drawn
2 m apart around x = 6 m, and as large as their Size times 0.05 for each metre to the camera, 20 m in front.

Seen from above, the picture of many_renderers.py, drawn by the Owner Matrix of an owner that is scaled evenly and unevenly: the scale moves the
particles apart and makes the model larger, along each axis of the owner; a sprite of a particle keeps its Size in metres. Without a Draw Matrix they are
drawn from the origin of the world, whatever the owner's scale, and so are cards that give a Position of their own: it is a place in the world."""
import math

from liberatools.engine_tests import LIMITED, Effect, Picture, Record, Scene, View, cell, must

FRAMES = 60
scene = Scene('units/units.lfxp', view=View(8, (6, 0, -20), (6, 0, 0), (0, 1, 0)), also=('unreal.mobile',), position=(2, 0, 0), scale=(2, 2, 2), cpu={'probes': cell('units/units.txt', 0, 1)})
for probe in range(2):
    for lane in range(4):
        scene.fact(f'{probe} {lane}', cell('units/units.txt', 3 + probe, 1 + lane))
for frame in range(1, FRAMES + 1):
    scene.place((2 + frame / 60, 0, 0)).step()
SCENES = {'probes': scene.step(1, seconds=0, rendered=True).read('end').picture('end')}
SCALES = {'even': (2, 2, 2), 'uneven': (2, 1.5, 3), 'unconnected': (2, 1.5, 3)}
SHAPES = {'the red sprite beside the green one': ('red', -1, 3, 2), 'the green sprite': ('green', 1.5, 3, 1), 'the red sprite beside the box': ('red', -1, -2, 2),
          'the blue box': ('blue', 1.5, -2, 1)}   # its colour, x, z, metres on an owner that is not scaled
ABOVE = View(20, (0, 10, 1), (0, 0, 1), size=400)
SCENES |= {f'{side}, {how}': Scene(Effect(f'effect-node/many-renderers{"" if how == "unconnected" else "-owner"}{file}.lfxp', scale=scale), view=ABOVE, also=also).step(10, rendered=True).picture('end')
           for side, file, also in (('CPU', '', LIMITED), ('GPU', '-gpu', ())) for how, scale in SCALES.items()}


def check(records: dict[str, Record]) -> None:
    if 'probes' in records:
        fields(records['probes'])
    edges = {name: shapes(records[name].pictures['end'], name) for name in records if name != 'probes'}
    for how, scale in SCALES.items():
        wide, _, deep = (1, 1, 1) if how == 'unconnected' else scale
        for shape, (color, x, z, metres) in SHAPES.items():
            across, along = (metres * wide, metres * deep) if color == 'blue' else (metres, metres)
            wanted = x * wide - across / 2, x * wide + across / 2, z * deep - along / 2, z * deep + along / 2
            for side in ('CPU', 'GPU'):
                if found := edges.get(f'{side}, {how}'):
                    must(max(abs(a - b) for a, b in zip(found[shape], wanted)) < .11,
                         f'{side}, {how}: {shape} goes from x, to x, from z, to z {[round(edge, 2) for edge in found[shape]]}, not {list(wanted)}')


def shapes(picture: Picture, name: str) -> dict[str, tuple[float, float, float, float]]:
    """From x, to x, from z, to z of each shape, in metres of the world."""
    pixel, found = picture.view.metres / picture.size, {}
    lit = [(x, y, color) for y in range(picture.size) for x in range(picture.size) for color in [picture.pixel(x, y)] if max(color) > .1]
    for shape, (color, _, z, _) in SHAPES.items():
        lane = ('red', 'green', 'blue').index(color)
        places = [((x + .5 - picture.size / 2) * pixel, picture.view.at[2] + (picture.size / 2 - y - .5) * pixel) for x, y, light in lit if light[lane] == max(light)]
        places = [place for place in places if (place[1] > 0) == (z > 0)]
        must(places, f'{name}: {shape} is drawn')
        found[shape] = tuple(pick(place[axis] for place in places) + part * pixel / 2 for axis in (0, 1) for pick, part in ((min, -1), (max, 1)))
    return found


def fields(record: Record) -> None:
    found = record['end'].cpu['probes']
    must(len(found) == 2, f'{len(found)} particles live, not 2')
    for probe, particle in enumerate(found.values()):
        wanted = [float(record.facts[f'{probe} {lane}']) for lane in range(4)]
        must(all(abs(a - b) < 2e-3 for a, b in zip(particle.color, wanted)), f'probe {probe} reads {particle.color}, Core {wanted}')
    picture, size = record.pictures['end'], next(iter(found.values())).size[1] * math.hypot(1, 20) * .05
    bright = picture.bright()
    for x in (5, 7):
        middle, _ = picture.where((x, 0, 0))
        reach = int(picture.size / picture.view.metres)
        lit = [(u, v) for v in range(picture.size) for u in range(int(middle) - reach, int(middle) + reach) if bright[v * picture.size + u] > .1]
        must(lit, f'no sprite is drawn around x = {x} m')
        across, high = ((max(row[lane] for row in lit) + min(row[lane] for row in lit) + 1) / 2 for lane in (0, 1))
        must(abs(across - middle) < 3 and abs(high - picture.size / 2) < 3, f'the sprite of x = {x} m stands {across - middle:.1f} and {high - picture.size / 2:.1f} pixels beside its place')
        tall = (max(row[1] for row in lit) - min(row[1] for row in lit) + 1) * picture.view.metres / picture.size
        must(.6 < tall / size < 1.2, f'the sprite of x = {x} m is {tall:.2f} m high; its size is {size:.2f} m')
