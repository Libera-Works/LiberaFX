"""A World Field card gives several outputs of one search, at a place and with Enabled, the same on the CPU and on the GPU (#520, #521, #523).

Tests/WorldFieldTests.FieldReads.cs: a particle rests 0.3 m beside and 0.5 m above the top of a ball of 1 m. Spawn reads the ball as a Local Field 0.4 m beside the
particle, Update as a World Field at the particle for a quarter of a second."""
import math

from liberatools.engine_tests import Effect, Record, Scene, cell, must

scene = Scene(Effect('wf/field-reads.lfxp', manual_root=True, cpu={'cpu': cell('wf/field-reads.txt', 0, 0)}, gpu={'gpu': 0}))
for frame in range(1, 41):
    scene.step()
    if frame in (5, 40):
        scene.read(f'{frame}')
SCENES = {'ball': scene}


def check(records: dict[str, Record]) -> None:
    far, near = math.hypot(.7, 1.5), math.hypot(.3, 1.5) - 1
    for when, read in records['ball'].reads.items():
        for side, particles in (('CPU', read.cpu['cpu']), ('GPU', read.gpu['gpu'])):
            (one,) = particles.values()
            wanted = (.7 / far, 1.5 / far, 0, far - 1)
            must(all(abs(a - b) < 1e-3 for a, b in zip(one.color, wanted)), f'step {when}, {side}: Spawn read {one.color} beside the particle, not {wanted}')
            distance, influence = one.size
            if when == '40':
                must((distance, influence) == (5, 0), f'step {when}, {side}: a card that is off says {one.size}, not its radius and 0')
            else:
                must(abs(distance - near) < 1e-3 and 0 < influence < 1, f'step {when}, {side}: the ball at the particle is {one.size}, not {near} m away')
