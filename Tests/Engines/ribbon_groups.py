"""A Spatial joins only particles of another group, or of the same one, or not those that are too near, on the CPU as on the GPU (#524).

One particle a second, by turns on the left and on the right, 2 m apart, rises 1 m a second. The sides are seen at x = -1 and x = 1; the steps
between them cross the middle."""
from liberatools.engine_tests import Record, Scene, View, must

METRES, SIDE = 6, 400
WANTED = {'plain': (True, True), 'other': (False, True), 'same': (True, False), 'apart': (False, True)}   # the sides, the steps
VIEW = View(METRES, (0, 2, -10), (0, 2, 0), (0, 1, 0), size=SIDE)
SCENES = {f'{kind}-{where}': Scene(f'topo/ribbon-groups-{kind}-{where}.lfxp', view=VIEW).step(330, rendered=True).picture('end')
          for kind in WANTED for where in ('cpu', 'gpu')}


def lit(picture, metres: float) -> int:
    """How many of the pixels one above the other at this distance from the middle are bright."""
    x = round(SIDE / 2 + metres * SIDE / METRES)
    return sum(picture.pixel(x, y)[1] > .25 for y in range(SIDE))


def check(records: dict[str, Record]) -> None:
    for kind, (sides, steps) in WANTED.items():
        for where in ('cpu', 'gpu'):
            picture = records[f'{kind}-{where}'].pictures['end']
            # A line along the side fills 2 m (133 pixels) of it; the steps only touch it with their ends.
            found = max(lit(picture, -1), lit(picture, 1)), lit(picture, 0)
            must((found[0] > 100) == sides, f'{kind} on the {where}: {found[0]} bright pixels along a side')
            must((found[1] > 15) == steps, f'{kind} on the {where}: {found[1]} bright pixels in the middle')
