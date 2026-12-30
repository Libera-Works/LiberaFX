"""Particles are born along a spline of the engine that lies on the owner (#105, docs/design/point-sets-attributes.md).

A closed Bezier curve, a circle of 3 m in the XZ plane, given with what each engine has for it: Path3D, Spline Container, Spline Component. After
one step at 3 m/s along the normal of the curve all 256 stand 5 cm above it."""
import math

from liberatools.engine_tests import Record, Scene, must

HANDLE = 3 * .5522847
CIRCLE = (((3, 0, 0), (0, 0, HANDLE)), ((0, 0, 3), (-HANDLE, 0, 0)), ((-3, 0, 0), (0, 0, -HANDLE)), ((0, 0, -3), (HANDLE, 0, 0)))
SCENES = {'circle': Scene('point-set/engine-spline.lfxp', names='point-set/engine-spline.system.txt', cpu=('node',), spline=CIRCLE).step().read('born')}
APART = .02   # an engine measures the length of its spline in steps of its own


def check(records: dict[str, Record]) -> None:
    particles = records['circle']['born'].cpu['node'].values()
    must(len(particles) == 256, f'{len(particles)} of 256 particles')
    for one in particles:
        x, y, z = one.position
        must(abs(math.hypot(x, z) - 3) < .05 and abs(y - .05) < .01, f'{one.id} is over the circle: {one.position}')
    quarters = [sum(one.position[0] * x > 0 and one.position[2] * z > 0 for one in particles) for x in (1, -1) for z in (1, -1)]
    must(min(quarters) > 50, f'they go all the way round: {quarters}')
