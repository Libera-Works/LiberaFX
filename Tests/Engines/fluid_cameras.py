"""A camera without perspective sees a fluid as a camera far away does: smoke from two sides and from two distances, and the light on water (docs/design/fluid-3d.md §5)."""
import math

from liberatools.engine_tests import Record, Scene, View, must

UP, HERE = (0, 1, 0), (.5, .5, .5)
FAR = 1000   # metres; from 150 m the edge of the smoke is still half a pixel off
WAYS = {'front': (0, 0, 1), 'slant': (-.51, -.41, .76)}
WATER = (.302, -.302, .905)


def flat(way: tuple, distance: float, metres: float, at: tuple) -> View:
    return View(metres, tuple(place - distance * along for place, along in zip(at, way)), at, UP, size=200)


def far(way: tuple, metres: float, at: tuple, distance: float) -> View:
    return View(metres, tuple(place - distance * along for place, along in zip(at, way)), at, UP, size=200, fov=math.degrees(2 * math.atan(metres / 2 / distance)))


smoke = Scene('samples/Fluid3DSmoke.lfxp', view=flat(WAYS['front'], 2, 1.5, HERE)).step(66, seconds=1 / 30, rendered=True)
for name, way in WAYS.items():
    for kind, view in (('near', flat(way, 2, 1.5, HERE)), ('back', flat(way, 40, 1.5, HERE)), ('far', far(way, 1.5, HERE, FAR))):
        smoke.look(view).step(1, seconds=0, rendered=True).picture(f'{name} {kind}')
water = Scene('f2d/shallow-water-source.lfxp', view=flat(WATER, 100, 60, (0, 0, 0))).step(60, rendered=True).picture('near').look(far(WATER, 60, (0, 0, 0), 20000)).step(1, seconds=0, rendered=True).picture('far')
SCENES = {'smoke': smoke, 'water': water}


def apart(one, other) -> tuple[float, float]:
    ways = [max(abs(a - b) for a, b in zip(one.pixel(x, y), other.pixel(x, y))) for y in range(one.size) for x in range(one.size)]
    return sum(ways) / len(ways), max(ways)


def check(records: dict[str, Record]) -> None:
    pictures, wrong = records['smoke'].pictures, []
    for name in WAYS:
        must(sum(value > .05 for value in pictures[f'{name} far'].bright()) > 1500, f'{name}: the smoke is in the picture')
        for kind in ('near', 'back'):
            mean, most = apart(pictures[f'{name} {kind}'], pictures[f'{name} far'])
            if mean > .0008 or most > .1:
                wrong.append(f'the smoke, {name}, {kind}: without perspective it is not what a camera far away sees: {mean:.5f} on average, at most {most:.3f}')
    mean, most = apart(records['water'].pictures['near'], records['water'].pictures['far'])
    must(records['water'].pictures['far'].pixel(100, 100)[2] > .1, 'the water is in the picture')
    if mean > .002:
        wrong.append(f'the water: without perspective it is not what a camera far away sees: {mean:.5f} on average, at most {most:.3f}')
    must(not wrong, '; '.join(wrong))
