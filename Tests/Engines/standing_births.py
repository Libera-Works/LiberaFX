"""An emitter that stands still gives the births of a long step their own ages, as if the time had passed in small steps (#624).

A particle flies 2 m/s along Z from the moment of its birth, so its place tells its age. The first step spreads nothing. An effect with a
fixed step starts with a step of no time, so there the first step that takes time spreads (its ten births are 1/600 s apart)."""
from liberatools.engine_tests import Record, Scene, distance, must

SPEED, STEP, LONG = 2, 1 / 60, 12   # m/s, seconds, steps


def stand(*steps: tuple[int, float]) -> Scene:
    scene = Scene('spread-births/standing-births.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0}).step()
    for frames, seconds in steps:
        scene.step(frames, seconds=seconds)
    return scene.read('end')


SCENES = {'long': stand((1, LONG * STEP)), 'small': stand((LONG, STEP))}


SCENES['fixed'] = Scene('spread-births/standing-births-fixed.lfxp', manual_root=True, interpolate=False, cpu=('cpu',), gpu={'gpu': 0}).step().read('first').step().read('second')

# #346: a rate with a Duration gives 10 births, and a Burst sends 3 times 5 from 0.02 s on, in one long step and in small ones.
for name, steps in (('timed long', (1, LONG * STEP)), ('timed small', (LONG, STEP))):
    SCENES[name] = Scene('spread-births/timed-births.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0}).step().step(steps[0], seconds=steps[1]).read('end')


def check(records: dict[str, Record]) -> None:
    for name in ('timed long', 'timed small'):
        read = records[name]['end']
        must(len(read.cpu['cpu']) == len(read.gpu['gpu']) == 25, f"{name}: {len(read.cpu['cpu'])} births on the CPU, {len(read.gpu['gpu'])} on the GPU, not 25")
    for when, steps in (('first', 1), ('second', 2)):
        found = records['fixed'][when].same_living('cpu', 'gpu', f'fixed, {when} step: ')
        must(len(found) >= 10 * steps - 1, f'fixed, {when} step: {len(found)} births')
        for key, sides in found.items():
            for side in sides:
                must(abs(side.position[2] / SPEED - (steps * STEP - key / 600)) < 1e-3, f'fixed, {when} step: particle {key} is at {side.position}, not born at its own time')
    records = {name: record for name, record in records.items() if name in ('long', 'small')}
    pairs = {name: record['end'].same_living('cpu', 'gpu', f'{name}: ') for name, record in records.items()}
    must(abs(len(pairs['long']) - len(pairs['small'])) <= 1, f"{len(pairs['long'])} births in one long step, {len(pairs['small'])} in small ones")
    must(len(pairs['long']) >= 118, f"{len(pairs['long'])} births, 600 a second are 118 to 130")
    for name, found in pairs.items():
        for key, (cpu, gpu) in found.items():
            must(distance(cpu.position, gpu.position) < 2e-3, f'{name}: particle {key} is at {cpu.position} on the CPU, {gpu.position} on the GPU')
            must(distance(cpu.color, gpu.color) < 2e-3, f'{name}: the Emitter Delta of particle {key}: CPU {cpu.color}, GPU {gpu.color}')
    for key in pairs['long'].keys() & pairs['small'].keys():
        one, other = (pairs[name][key][0].position for name in ('long', 'small'))
        must(distance(one, other) < 2e-3, f'particle {key} is at {one} after the long step, at {other} after small ones')
    ages = sorted(pair[0].position[2] / SPEED for pair in pairs['long'].values())
    late = [age for age in ages if age < LONG * STEP - 1e-4]
    must(len(late) > 100 and all(b - a > 1e-3 for a, b in zip(late, late[1:])), f'the births of the long step do not have their own ages: {late[:5]}')
