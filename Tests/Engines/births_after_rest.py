"""What the owner goes while the effect stands still is not the way of a birth (#574, docs/design/spread-births.md).

The owner flies, the time of the effect stops, the owner is put 100 m away, and the game goes on. The births of the first step after that are
all at the new place, on the GPU as on the CPU, and none lies on the way between. Nor is the way in the Emitter Delta of their Spawn: particles
that take it for their Velocity fly with the owner before the rest, and stand still when they are born after it."""
from liberatools.engine_tests import Record, Scene, distance, must

BEGIN, NEW = (1, 2, 3), (100, 2, 3)
BORN = tuple(new - begin + own for new, begin, own in zip(NEW, BEGIN, (0, 1, 0)))   # in effect space, at the point (0, 1, 0) of the owner
NEAR = 1e-3


def rest(effect: str, **roles) -> Scene:
    return Scene(f'spread-births/{effect}.lfxp', manual_root=True, position=BEGIN, **roles) \
        .step(12, move=(.5, 0, 0), turn=20).read('before').time_scale(0).place(NEW).step(2).time_scale(1).step().read('after').step().read('later')


PLACES = {'cpu': ('cpu',), 'gpu': {'gpu': 0}, 'names': 'spread-births/spread-births.txt'}
SCENES = {'on': rest('spread-births', **PLACES), 'off': rest('spread-births-off', **PLACES),
          'inherit': rest('stopped-births', cpu=('inherit',), gpu={'gpuInherit': 512}, names='spread-births/stopped-births.txt')}
WITHOUT = {engine: 'it works out the way of the emitter itself until its step F2 of foundation 2 (#574)' for engine in ('unity', 'unreal')}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        roles = ('inherit', 'gpuInherit') if name == 'inherit' else ('cpu', 'gpu')
        before, after = (record[when].same_living(*roles, f'{name}, {when}: ') for when in ('before', 'after'))
        born = [after[key] for key in after.keys() - before.keys()]
        must(9 <= len(born) <= 11, f'{name}: {len(born)} births in the step after the rest, ten a frame')
        for pair in born:
            for side, one in zip(('CPU', 'GPU'), pair):
                must(distance(one.position, BORN) < NEAR, f'{name}: particle {one.id} of the {side} is born at {one.position}, not where the owner is')
        if name == 'inherit':
            later = record['later'].same_living(*roles, f'{name}, later: ')
            for key, pair in after.items():
                for side, one, next_ in zip(('CPU', 'GPU'), pair, later[key]):   # half a metre a second, the way of the owner in a step
                    speed = distance(one.position, next_.position) * 60
                    must(abs(speed - (.5 if key in before else 0)) < .02, f'particle {key} of the {side} flies {speed} m/s')
