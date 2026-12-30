"""The births of a frame lie along the way of a moving emitter, and the GPU has each where the CPU has it (#437).

The owner flies and turns. With the switch off (#502) the births of a frame are together at the owner's new place, and the emitter has
not moved since: no Emitter Delta. The Color holds what the Emitter Delta of the last Update made of the position; its alpha the ID."""
from liberatools.engine_tests import Record, Scene, distance, must

NEAR = 1e-4


def fly(effect: str) -> Scene:
    return Scene(f'spread-births/{effect}.lfxp', manual_root=True, position=(1, 2, 3), cpu=('cpu',), gpu={'gpu': 0}) \
        .step(12, move=(.5, 0, 0), turn=20).read('end')


SCENES = {'on': fly('spread-births'), 'off': fly('spread-births-off')}
for scene in SCENES.values():
    scene.names = 'spread-births/spread-births.txt'


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        pairs = record['end'].same_living('cpu', 'gpu', f'{name}: ')
        must(len(pairs) >= 118, f'{name}: {len(pairs)} births, ten a frame are 118 to 120')
        for key, (cpu, gpu) in pairs.items():
            must(cpu.color[3] == gpu.color[3], f'{name}: particle {key} has another whole quotient: CPU {cpu.color[3]}, GPU {gpu.color[3]}')
            must(distance(cpu.position, gpu.position) < 2e-3, f'{name}: particle {key} is at {cpu.position} on the CPU, {gpu.position} on the GPU')
        births = [pairs[key][0] for key in sorted(pairs)]
        together = sum(distance(one.position, next_.position) < NEAR for one, next_ in zip(births, births[1:]))
        if name == 'on':
            must(together == 0, f'on: {together} births are on the place of another')
            for key, (cpu, gpu) in pairs.items():
                must(distance(cpu.color, gpu.color) < 2e-3, f'on: the Emitter Delta of particle {key}: CPU {cpu.color}, GPU {gpu.color}')
            continue
        newborn = [pair for pair in pairs.values() if distance(pair[0].position, births[-1].position) < NEAR]
        must(len(newborn) > 1, 'off: the births of the last frame are not together')
        for cpu, gpu in newborn:
            must(max(distance(cpu.color, cpu.position), distance(gpu.color, cpu.position)) < 2e-3, f'off: the emitter moved since particle {cpu.id} was born')
