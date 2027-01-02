"""A GPU particle knows when its owner jumped, how far, and why (Owner Discontinuity, #128, #404).

Another camera of the game is told too, however near it is, and a parent that gets another parent (#647). It keeps Color = (jumps so far, Kind, Distance, 1), Velocity = Offset, and Position = the point (1, 2, 3), moved by the Delta Matrix. An
ordinary move is no jump. Positions inside an effect count from where its owner stood at first."""
from liberatools.engine_tests import Record, Scene, View, distance, must, turned

BEGIN, REATTACH, CAMERA_CUT = ((1, .5, 1), 17, (0, 1, 0)), -1, -3
MOVED = ((1.25, .5, 1), 17, (0, 1, 0))
FROM, TO = ((2, -1, 4), 40, (1, 2, 3)), ((-3, .5, 1), -63, (-1, 1, .5))
JUMP = ((0, 3, 2), 52, (1, 0, 0))
PARENT = ((-1, 1, -1), -23, (0, 0, 1))
NONE = ((0, 0, 0), 0, (0, 1, 0))
# Both scenes name it: the engines would begin with cameras of their own, and URP is asked only what has one.
FIRST = View(8, (0, 0, -20), up=(0, 1, 0))
SCENES = {'jumps': Scene('emitter-delta/owner-jump.lfxp', manual_root=True, position=BEGIN[0], turn=BEGIN[1], about=BEGIN[2], gpu={'gpu': 0}, view=FIRST)
          .step(5).read('begin').report_discontinuity(FROM, TO, 7).step(5).read('told').place(*MOVED).step(5).read('moved')
          .place(*JUMP).report_jump(3).step(5).read('jumped').new_parent(*PARENT).step(5).read('parent'),
          'near': Scene('emitter-delta/owner-jump.lfxp', manual_root=True, gpu={'gpu': 0}, view=FIRST).step(5)
          .other_camera(View(8, (0, 0, -19), up=(0, 1, 0))).step(5).read('another camera')
          .new_parent((0, 0, 0)).step(5).read('a parent').carry().step(5).read('its parent')}
WANTED = {'begin': (0, 0, NONE, NONE), 'told': (1, 7, FROM, TO), 'moved': (1, 7, FROM, TO), 'jumped': (2, 3, MOVED, JUMP), 'parent': (3, REATTACH, JUMP, PARENT)}


def through(point: tuple, before: tuple, after: tuple) -> tuple:
    """Where a point goes that hangs on the owner."""
    local = turned(tuple(a - b for a, b in zip(point, before[0])), -before[1], before[2])
    return tuple(a + b for a, b in zip(turned(local, after[1], after[2]), after[0]))


def check(records: dict[str, Record]) -> None:
    told = {when: next(iter(read.gpu['gpu'].values())).color[:2] for when, read in records['near'].reads.items()}
    wanted = {'another camera': (1, CAMERA_CUT), 'a parent': (2, REATTACH), 'its parent': (3, REATTACH)}
    must(told == wanted, f'(jumps, kind) are {told}, not {wanted}')
    for when, (jumps, kind, before, after) in WANTED.items():
        found = records['jumps'][when].gpu['gpu']
        must(len(found) > 0, f'{when}: no GPU particle lives')
        particle = next(iter(found.values()))
        offset = tuple(a - b for a, b in zip(after[0], before[0]))
        must(particle.color[:2] == (jumps, kind), f'{when}: (jumps, kind) is {particle.color[:2]}, not {(jumps, kind)}')
        must(abs(particle.color[2] - distance(offset, (0, 0, 0))) < 1e-3, f'{when}: the distance is {particle.color[2]}, not {distance(offset, (0, 0, 0))}')
        must(distance(particle.velocity, offset) < 1e-3, f'{when}: the offset is {particle.velocity}, not {offset}')
        moved = tuple(a - b for a, b in zip(through(tuple(a + b for a, b in zip(BEGIN[0], (1, 2, 3))), before, after), BEGIN[0]))
        must(distance(particle.position, moved) < 1e-3, f'{when}: the Delta Matrix moves the point to {particle.position}, not to {moved}')
