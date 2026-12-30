"""Particles ride along a spline of the engine with Follow Curve (#164, docs/site/engine-splines.md).

Eight are born at every 45 degrees of a circle of 3 m, and go 1/16 of it in a second."""
import math

from liberatools.engine_tests import LIMITED, Record, Scene, must

HANDLE = 3 * .5522847
CIRCLE = (((3, 0, 0), (0, 0, HANDLE)), ((0, 0, 3), (-HANDLE, 0, 0)), ((-3, 0, 0), (0, 0, -HANDLE)), ((0, 0, -3), (HANDLE, 0, 0)))
SCENES = {'ride': Scene('engine-content/spline-follow.lfxp', names='engine-content/spline-follow.txt', cpu=('system',), spline=CIRCLE, also=LIMITED)
          .step().read('born').step(60).read('later')}


def check(records: dict[str, Record]) -> None:
    for when, shift, near in (('born', 0, 1), ('later', 22.5, 2)):
        places = [one.position for one in records['ride'][when].cpu['system'].values()]
        must(len(places) == 8, f'{when}: {len(places)} of 8 particles')
        for x, y, z in places:
            off = (math.degrees(math.atan2(z, x)) + 22.4) % 45 - 22.4
            must(abs(math.hypot(x, z) - 3) < .05 and abs(y) < .05 and abs(abs(off) - shift) < near, f'{when}: ({x:.2f}, {y:.2f}, {z:.2f}) is {off:.1f} degrees off the grid, not {shift}')
        turns = sorted(math.degrees(math.atan2(z, x)) % 360 for x, _, z in places)
        must(all(40 < b - a < 50 for a, b in zip(turns, turns[1:])), f'{when}: each has its own place: {[round(turn) for turn in turns]}')
