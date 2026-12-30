"""Particles start on a shape and in it (#192, docs/design/shape-attribute.md), on the CPU and on the GPU.

surface and inside: a sphere of radius 1 of the Attribute Graph, its Point Set and the formula of the emitter sphere. solid: the same sphere
with a twist, whose inside is a Point Set with weights by volume. text: the points of a text (#116). file: the three points of a file (#115)."""
from liberatools.engine_tests import Record, Scene, distance, must

SHAPES = ('surface', 'inside', 'solid', 'text', 'file')
POINTS = ((0, 0, .5), (.5, 0, 0), (0, .8, 0))   # right, up and front in metres; the file has centimetres and other axes
SCENES = {**{f'CPU {shape}': Scene(f'point-set/emit-shape-{shape}.lfxp', names=f'point-set/emit-shape-{shape}.node.txt', cpu=('node',)).step().read('born')
             for shape in SHAPES},
          **{f'GPU {shape}': Scene(f'point-set/gpu-emit-shape-{shape}.lfxp', manual_root=True, gpu={'node': 0},
                                   names=f'point-set/gpu-emit-shape-{shape}.node.txt').step(10).read('born') for shape in SHAPES}}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        side, shape = name.split()
        places = [one.position for one in (record['born'].cpu if side == 'CPU' else record['born'].gpu)['node'].values()]
        must(len(places) >= 64, f'{name}: {len(places)} particles')
        if shape == 'file':
            found = [sum(distance(at, point) < .005 for at in places) for point in POINTS]
            must(min(found) > 0 and sum(found) == len(places), f'{name}: on the three points {found} of {len(places)}')
            continue
        radii = [distance(at, (0, 0, 0)) for at in places]
        middle = [sum(at[axis] for at in places) / len(places) for axis in range(3)]
        must(max(radii) < (1.05 if shape == 'text' else 1.01), f'{name}: every particle is in the sphere: {max(radii)}')
        must(distance(middle, (0, 0, 0)) < .35, f'{name}: they are all around: {middle}')
        if shape == 'text':   # flat, upright, as wide as the word
            low, high = ([way(at[axis] for at in places) for axis in range(3)] for way in (min, max))
            must(low[0] < -.7 and high[0] > .7 and -.2 < low[1] and high[1] < .2 and -.002 < low[2] and high[2] < .002, f'{name}: they stand on the word: {low} .. {high}')
        elif shape == 'surface':   # the flat faces of the sphere lie a little inside
            must(min(radii) > .94, f'{name}: every particle is on the surface: {min(radii)}')
        else:   # filled evenly, a third is nearer to the middle than 0.7
            inner = sum(radius < .7 for radius in radii)
            must(len(places) / 8 < inner < len(places) * 5 / 8, f'{name}: the inside is filled: {inner} of {len(places)} are nearer than 0.7')
