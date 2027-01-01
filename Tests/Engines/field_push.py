"""The wind of an effect pushes a rigid body of the engine as fast as it says, at every rate of pictures and physics (#647, docs/site/fields.md).

The Gust publishes wind of 3 m/s2 that blows up in a box of 1 m around it, with 2 m around the box where it gets weaker, and it pushes the physics of the
engine. What a body gets falls in a straight line with the distance from the middle, to nothing at 2 m and the corner of the box. A body of 5 kg goes
up for a second. The same wind as a burst pushes once, and as a whirl it drives the body around +y, the way it drives particles. In a world of its
own (the scene that a camera sees) it pushes the body that is there. gust-later is the burst with a Delay of 0.5 s that a node gives."""
from liberatools.engine_tests import Record, Scene, View, must

PICTURES, REACH, STRENGTH, START = 60, 2 + 3 ** .5, 3, .5


def scene(physics: int, effect: str = 'gust', paused: int = 0, **view) -> Scene:
    started = Scene(f'wf/{effect}.lfxp', plays=False, **view).physics_rate(physics).body('ball', (START, 0, 0)).body('far', (8, 0, 0)).step(6, rendered=True).play()
    if paused:
        started = started.pause().step(paused, rendered=True).pause(False)
    return (started.step(12, rendered=True).read('soon').step(PICTURES - 12, rendered=True).read('after a second'))


RATES = (30, 60, 120)
SCENES = {f'{physics} steps of physics': scene(physics) for physics in RATES} | {'seen by a camera': scene(60, view=View(8))} | {
    f'{effect}, {physics}': scene(physics, effect) for effect in ('gust-once', 'gust-later', 'whirl') for physics in RATES} | {'gust-once, paused at its start': scene(60, 'gust-once', 12)}


def wanted() -> float:
    """The speed after a second, in small steps."""
    speed = height = 0.0
    for _ in range(1000):
        speed += STRENGTH * max(0, 1 - (START ** 2 + height ** 2) ** .5 / REACH) / 1000
        height += speed / 1000
    return speed


def check(records: dict[str, Record]) -> None:
    speeds = {name: record['after a second'].bodies for name, record in records.items()}
    up = {name: round(found['ball'][1], 3) for name, found in speeds.items() if not name.startswith(('gust-once', 'gust-later', 'whirl'))}
    wrong = []
    # The first and the last step of the physics may be missing.
    if any(abs(value - wanted()) > .1 * wanted() for value in up.values()):
        wrong.append(f'after a second the body goes up with {up} m/s, not {wanted():.3f}')
    once = {name: round(found['ball'][1], 3) for name, found in speeds.items() if name.startswith(('gust-once', 'gust-later'))}
    full = STRENGTH * (1 - START / REACH)
    if any(abs(value - full) > .01 for value in once.values()):
        wrong.append(f'a burst pushes once, with {full:.3f} m/s, not {once}')
    early = {name: record['soon'].bodies['ball'] for name, record in records.items() if name.startswith('gust-later')}
    if any(max(map(abs, speed)) > 1e-4 for speed in early.values()):
        wrong.append(f'a burst waits for its Delay: {early}')
    # +y x +x is -z; soon after the start it has not gone far
    around = {name: tuple(round(value, 3) for value in record['soon'].bodies['ball']) for name, record in records.items() if name.startswith('whirl')}
    if any(speed[2] >= 0 or abs(speed[1]) > 1e-4 for speed in around.values()):
        wrong.append(f'the whirl drives the body from +x to -z: {around}')
    if any(max(map(abs, found['far'])) > 1e-4 for found in speeds.values()):
        wrong.append(f'the body that is far away stays: {speeds}')
    must(not wrong, '; '.join(wrong))
