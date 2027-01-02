"""Smoke with the shape of a Field (docs/design/fluid-fill.md): a ball that stands still looks the same after a second, and one that only starts with the shape is blown away.

The box is 1 m wide, and the ball stands in its middle: 0.2 m, and 0.1 m of soft edge."""
from liberatools.engine_tests import Picture, Record, Scene, View, must

SCENES = {kind: Scene(f'wf/fluid-fill-{kind}.lfxp', view=View(1.2, (.5, .5, -3), (.5, .5, .5), (0, 1, 0), size=200)).step(4, rendered=True).picture('early')
          .step(60, rendered=True).picture('late') for kind in ('still', 'start')}
METRE = 200 / 1.2   # pixels


def lit(picture: Picture, inner: float, outer: float) -> float:
    """The part of the pixels between two distances from the middle, in metres, that shows smoke."""
    middle = (picture.size - 1) / 2
    there = [value > .051 for at, value in enumerate(picture.bright())
             if inner * METRE <= ((at % picture.size - middle) ** 2 + (at // picture.size - middle) ** 2) ** .5 < outer * METRE]
    return sum(there) / len(there)


def differs(a: Picture, b: Picture) -> float:
    """The part of the pixels that changed."""
    return sum(abs(x - y) > .02 for x, y in zip(a.bright(), b.bright())) / a.size ** 2


def check(records: dict[str, Record]) -> None:
    for kind, record in records.items():
        early = record.pictures['early']
        must(lit(early, 0, .17) > .98, f'{kind}: only {lit(early, 0, .17):.0%} of the ball shows smoke: the Field does not fill it')
        must(lit(early, .34, .48) < .02, f'{kind}: {lit(early, .34, .48):.0%} outside the ball shows smoke')
    still, start = (differs(records[kind].pictures['early'], records[kind].pictures['late']) for kind in ('still', 'start'))
    must(still < .001, f'{still:.1%} of the picture changed after a second: the smoke does not stand still')
    must(start > .03, f'only {start:.1%} of the picture changed after a second: the smoke that starts with the shape does not move')
