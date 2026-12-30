"""The Emitter Delta Matrix of a step is the same on the CPU and on the GPU (#182).

The owner goes half a metre and turns by 10 degrees every frame. A CPU and a GPU system write Decompose(Emitter Delta Matrix) into their
particle: the position, and the rotation as a quaternion into the Color. The Velocity of the GPU particle is the Emitter Delta Position."""
from liberatools.engine_tests import Record, Scene, distance, must

SCENES = {'delta': Scene('emitter-delta/emitter-delta.lfxp', manual_root=True, position=(1, 2, 3), cpu=('cpu',), gpu={'gpu': 0})
          .step(8, move=(.5, 0, 0), turn=10, about=(0, 1, 0)).read('end')}


def check(records: dict[str, Record]) -> None:
    read = records['delta']['end']
    must(1 in read.cpu['cpu'] and read.gpu['gpu'], 'a particle of the CPU and one of the GPU live')
    cpu, gpu = read.cpu['cpu'][1], next(iter(read.gpu['gpu'].values()))
    must(1 - abs(cpu.color[3]) > 1e-3 and distance(cpu.position, (0, 0, 0)) > .1, f'the delta turns and moves: {cpu.position}, {cpu.color}')
    for what, one, other in (('position', cpu.position, gpu.position), ('rotation', cpu.color, gpu.color)):
        must(all(abs(a - b) < 1e-4 + 1e-4 * abs(a) for a, b in zip(one, other)), f'the {what} of the delta: CPU {one}, GPU {other}')
    must(abs(distance(gpu.velocity, (0, 0, 0)) - .5) < 1e-3, f'the Emitter Delta Position is half a metre long: {gpu.velocity}')
