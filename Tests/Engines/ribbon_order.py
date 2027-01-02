"""GPU ribbons that lie over each other look the same in every play (#634), and Shortest Path joins a row of 100 particles to its end (#650, docs/design/topology-backend.md).

The same effect plays three times. Its strips are half transparent, each in a colour of its own, so another order of them is another picture."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

ROW = 100
SCENES = {name: Scene(Effect('fixed-step/ribbon-order.lfxp', manual_root=True, gpu={'ribbons': 0}, topologies=('ribbons',)), view=View(6, (0, 1, -10), (0, 1, 0), (0, 1, 0), size=400))
          .step(60, rendered=True).picture('end').read('end') for name in ('first', 'second', 'third')}


def check(records: dict[str, Record]) -> None:
    first = records['first']
    path, near = first['end'].topologies['ribbons']
    must((path.points, path.segments) == (2 * ROW - 2, ROW - 1), f'Shortest Path joins {path.segments} pairs of {ROW} particles in a row')
    must(near.segments > ROW, f'the wide strips lie over each other: {near.segments}')
    must(sum(value > .05 for value in first.pictures['end'].bright()) > 500, 'the ribbons are seen')
    for name in ('second', 'third'):
        for one, other in zip((path, near), records[name]['end'].topologies['ribbons']):
            must(one.places == other.places, f'{name}: the strips stand in another order')
        wrong = sum(a != b for a, b in zip(first.pictures['end'].texels, records[name].pictures['end'].texels))
        must(wrong == 0, f'{name}: {wrong} numbers of the picture differ from the first play')
