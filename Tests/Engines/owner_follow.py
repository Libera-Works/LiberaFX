"""What hangs on the owner is drawn where the owner is now, also between two fixed steps (#283, docs/design/time-determinism.md).

An effect of 30 steps a second on an owner that goes 20 m/s and turns 90 degrees a second, at 144 fps. With Render Interpolation the Draw
Matrices are the owner's pose in every frame (one of them 2 m above it); without it they lag. What is simulated is the same.
In a second effect the first draw has half the size, and the size comes through a Named Reroute (#648)."""
from liberatools.engine_tests import Record, Scene, cell, distance, must, turned

FPS, BEGIN, Z = 144, (100, 50, 3), (0, 0, 1)
OFFSETS = ((0, 2, 0), (0, 0, 0))


def owner(frame: int) -> tuple:
    return (BEGIN[0] + 20 * frame / FPS, *BEGIN[1:]), 90 * frame / FPS, Z


def follow(interpolate: bool, effect: str = 'owner-follow') -> Scene:
    scene = Scene(f'fixed-step/{effect}.lfxp', also=('unreal.mobile',), manual_root=True, position=BEGIN, cpu=('world',), interpolate=interpolate,
                  nodes={f'{group} {row}': cell(f'fixed-step/{effect}.txt', group, row + 1) for group in range(2) for row in range(4)})
    for frame in range(1, FPS // 2 + 1):
        scene.place(*owner(frame)).step(seconds=1 / FPS).read(str(frame), only_ids=True)
    return scene.interpolate(False).read('end')


SCENES = {'on': follow(True), 'off': follow(False), 'size': follow(True, 'owner-follow-size')}


def farthest(record: Record, frame: int, sizes: tuple = (1, 1)) -> float:
    """How far a drawn point, or the end of a drawn axis, is from the owner's."""
    place, turn, about = owner(frame)
    rows = record[str(frame)].effects[0].nodes
    worst = 0
    for group, offset in enumerate(OFFSETS):
        m = [rows[f'{group} {row}'] for row in range(4)]
        at = tuple(m[lane][3] + BEGIN[lane] for lane in range(3))
        wanted = tuple(a + b for a, b in zip(turned(offset, turn, about), place))
        ends = [distance(tuple(m[lane][axis] for lane in range(3)), turned(tuple(sizes[group] * (axis == lane) for lane in range(3)), turn, about)) for axis in (0, 1)]
        worst = max(worst, distance(at, wanted), *ends)
    return worst


def check(records: dict[str, Record]) -> None:
    on, off = ([farthest(records[name], frame) for frame in range(1, FPS // 2 + 1)] for name in ('on', 'off'))
    must(max(on) < 1e-3, f'with interpolation a Draw Matrix is {max(on)} m from its owner')
    size = max(farthest(records['size'], frame, (.5, 1)) for frame in range(1, FPS // 2 + 1))
    must(size < 1e-3, f'with its size through a Named Reroute a Draw Matrix is {size} m from its owner')
    must(max(off) > .05, f'without interpolation it should lag between two steps; the farthest is {max(off)} m')
    must(len(records['on']['end'].cpu['world']) > 0 and records['on']['end'].cpu == records['off']['end'].cpu, 'interpolation changes what is simulated')
