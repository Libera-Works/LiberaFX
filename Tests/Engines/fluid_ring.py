"""A Fluid 2D whose source is a ring, with a drain in the middle (docs/site/fluid.md): first a ring with nothing in it, later the smoke has run to the middle.

The fluid is a square of 100 units in the middle of the picture, its ring has a radius of 30."""
from liberatools.engine_tests import Picture, Record, Scene, View, must

SCENES = {'ring': Scene('f2d/ring-drain.lfxp', view=View(120, (0, 0, -200), (0, 0, 0), (0, 1, 0), size=200))
          .step(6, rendered=True).picture('early').step(114, rendered=True).picture('late')}
UNIT = 200 / 120   # pixels


def lit(picture: Picture, inner: float, outer: float) -> float:
    """The part of the pixels between two distances from the middle, in units, that shows smoke."""
    middle = (picture.size - 1) / 2
    there = [value > .051 for at, value in enumerate(picture.bright())
             if inner * UNIT <= ((at % picture.size - middle) ** 2 + (at // picture.size - middle) ** 2) ** .5 < outer * UNIT]
    return sum(there) / len(there)


def check(records: dict[str, Record]) -> None:
    early, late = (records['ring'].pictures[when] for when in ('early', 'late'))
    for name, picture in (('early', early), ('late', late)):
        must(lit(picture, 28, 32) > .95, f'{name}: only {lit(picture, 28, 32):.0%} of the line of the ring shows smoke')
        must(lit(picture, 42, 49) < .05, f'{name}: {lit(picture, 42, 49):.0%} outside the ring shows smoke')
    must(lit(early, 0, 15) < .02, f'{lit(early, 0, 15):.0%} of the middle shows smoke at once: the source is no ring')
    must(lit(late, 0, 15) > .95, f'only {lit(late, 0, 15):.0%} of the middle shows smoke after two seconds: the drain does not draw it in')
