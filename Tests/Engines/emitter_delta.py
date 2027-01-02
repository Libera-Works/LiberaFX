"""The Emitter Delta Matrix of a step is the same on the CPU and on the GPU (#182).

The owner goes half a metre and turns by 10 degrees every frame. A CPU and a GPU system write Decompose(Emitter Delta Matrix) into their
particle: the position, and the rotation as a quaternion into the Color. The Velocity of the GPU particle is the Emitter Delta Position.

After a frame of a whole second (#632) the same holds for the speed that births take over from their emitter: the effect has a fixed step, runs 4
steps of that second and drops the rest, and the emitter flies on evenly. So no particle may fly faster than before, and the births lie along
the whole way without a gap. Spawn has the way of a step as the Velocity, in metres a second."""
from liberatools.engine_tests import Record, Scene, distance, must

SCENES = {'delta': Scene('emitter-delta/emitter-delta.lfxp', manual_root=True, position=(1, 2, 3), cpu=('cpu',), gpu={'gpu': 0})
          .step(8, move=(.5, 0, 0), turn=10, about=(0, 1, 0)).read('end')}
WAY = .25   # of the emitter in a sixtieth of a second, metres


def long_frame(**turning) -> Scene:
    """The births of the long frame are those that 'after' has and 'before' has not; 'later' is one step on.
    Those of 'still' were born before the emitter moved, those that 'begun' has too in the step in which its way began. A quarter of a step lies
    before the way, which keeps every frame clear of the edge of a step, so that step has three quarters of the speed."""
    return Scene('spread-births/stopped-births-fixed.lfxp', manual_root=True, interpolate=False, position=(1, 2, 3), cpu=('inherit',), gpu={'gpuInherit': 512},
                 names='spread-births/stopped-births.txt').step().step(seconds=1 / 240).read('still').step(move=(WAY, 0, 0), **turning).read('begun').step(11, move=(WAY, 0, 0), **turning).read('before') \
        .step(seconds=1, move=(WAY * 60, 0, 0), **{name: value * 60 if name == 'turn' else value for name, value in turning.items()}).read('after') \
        .step(move=(WAY, 0, 0), **turning).read('later')


SCENES |= {'long': long_frame(), 'long, turning': long_frame(turn=2, about=(0, 1, 0))}


def check(records: dict[str, Record]) -> None:
    read = records['delta']['end']
    must(1 in read.cpu['cpu'] and read.gpu['gpu'], 'a particle of the CPU and one of the GPU live')
    cpu, gpu = read.cpu['cpu'][1], next(iter(read.gpu['gpu'].values()))
    must(1 - abs(cpu.color[3]) > 1e-3 and distance(cpu.position, (0, 0, 0)) > .1, f'the delta turns and moves: {cpu.position}, {cpu.color}')
    for what, one, other in (('position', cpu.position, gpu.position), ('rotation', cpu.color, gpu.color)):
        must(all(abs(a - b) < 1e-4 + 1e-4 * abs(a) for a, b in zip(one, other)), f'the {what} of the delta: CPU {one}, GPU {other}')
    must(abs(distance(gpu.velocity, (0, 0, 0)) - .5) < 1e-3, f'the Emitter Delta Position is half a metre long: {gpu.velocity}')
    for name in ('long', 'long, turning'):
        before, after, later = (records[name][when].same_living('inherit', 'gpuInherit', f'{name}, {when}: ') for when in ('before', 'after', 'later'))
        born = sorted(after.keys() - before.keys())
        must(len(born) >= 38, f'{name}: {len(born)} births in the long frame, 4 steps of ten are 40')
        still, begun = (records[name][when].same_living('inherit', 'gpuInherit', f'{name}, {when}: ') for when in ('still', 'begun'))
        must(after.keys() & begun.keys() - still.keys(), f'{name}: no birth in the step in which the way began')
        for key in after.keys() - still.keys():
            speeds = [tuple((b - a) * 60 for a, b in zip(one.position, next_.position)) for one, next_ in zip(after[key], later[key])]
            must(distance(*speeds) < .02, f'{name}: particle {key} flies {speeds[0]} on the CPU and {speeds[1]} on the GPU')
            if name == 'long':
                way = WAY * .75 if key in begun else WAY
                for side, speed in zip(('CPU', 'GPU'), speeds):
                    must(distance(speed, (way, 0, 0)) < .02, f'{name}: particle {key} of the {side}{", born in it," if key in born else ""} flies {speed}, its emitter {way} a step')
        places = [after[key][1].position for key in born]
        ends, gap = distance(places[0], places[-1]), max(distance(a, b) for a, b in zip(places, places[1:]))
        must(name != 'long' or (ends > WAY * 60 * .9 and gap < WAY * 60 / 20), f'{name}: the births lie along {ends} m with a gap of {gap}')
