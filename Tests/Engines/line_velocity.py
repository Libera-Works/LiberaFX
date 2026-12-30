"""A line that passes fast carries dust further than one that passes slowly, on the GPU as by the CPU's rule (#350, docs/design/world-layers.md).

Two heads fly along x at 3 and at 6 m/s, 1.2 and 2.4 m high; each blows a heap of 300 GPU particles with the velocity of its line. How far the middle
of a heap comes is what WorldFieldTests.LineVelocity.cs calculates on the CPU."""
import statistics

from liberatools.engine_tests import Record, Scene, must

HEAPS = {'slow': (1.2, 1.69), 'fast': (2.4, 2.89)}   # its height, and how far it is carried in 3 s
SCENES = {'heaps': Scene('wf/line-carry.lfxp', gpu={'dust': 0}).step(1, seconds=0, rendered=True).step(3, rendered=True).read('before').step(177, rendered=True).read('after')}


def check(records: dict[str, Record]) -> None:
    for name, (height, wanted) in HEAPS.items():
        middle = {}
        for when in ('before', 'after'):
            heap = [particle.position[0] for particle in records['heaps'][when].gpu['dust'].values() if abs(particle.position[1] - height) < .5]
            must(len(heap) > 200, f'{when}: the {name} heap has {len(heap)} particles')
            middle[when] = statistics.median(heap)
        must(abs(middle['before']) < .1, f'the {name} heap lies still before the line passes: {middle["before"]:.2f} m')
        must(abs(middle['after'] - wanted) < .1, f'the {name} line carries its heap {middle["after"]:.2f} m, not {wanted}')
