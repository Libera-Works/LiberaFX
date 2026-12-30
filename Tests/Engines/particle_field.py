"""A Particle Field gathers GPU particles as it gathers CPU particles (#120, #404).

A GPU and a CPU system hold the same three particles. CPU particles read both fields at the same places (Color = force, influence): the
density, the velocity, and an attribute of the user's. The owner is turned: the velocity turns with it, the attribute does not."""
from liberatools.engine_tests import Record, Scene, cell, must

APART = None   # when the GPU's grid arrives is up to the engine
LONGEST = 120
FIELDS = ('density', 'velocity', 'attribute')
scene = Scene('wf/particle-field.lfxp', manual_root=True, position=(.3, -.2, .25),
              cpu={f'{side} {name}': cell('wf/particle-field.txt', row + 1, column) for row, name in enumerate(FIELDS) for column, side in ((1, 'gpu'), (2, 'cpu'))})
scene.step(move=(0, 0, 0), turn=23, about=(0, 1, 0), rendered=True)
for frame in range(LONGEST):
    scene.step(rendered=True)
SCENES = {'both': scene.read('end')}


def check(records: dict[str, Record]) -> None:
    read = records['both']['end']
    for name in FIELDS:
        gpu, cpu = read.cpu[f'gpu {name}'], read.cpu[f'cpu {name}']
        must(len(cpu) == 2 and gpu.keys() == cpu.keys(), f'{name}: two particles read each field, not {len(gpu)} and {len(cpu)}')
        for key, particle in cpu.items():
            must(particle.color[3] > .01, f'{name}: the field of the CPU says nothing: {particle.color}')
            must(all(abs(a - b) < 1e-3 * (1 + abs(b)) for a, b in zip(gpu[key].color, particle.color)), f'{name}, particle {key}: GPU {gpu[key].color}, CPU {particle.color}')
