"""Particles bounce off an SDF Field with Collide Field, the same on the CPU and on the GPU, and a World Field node reads the Field at a place (#562).

Tests/WorldFieldTests.CollideField.cs: a particle falls on a ball of 1 m, 0.3 m beside its top. The place is 0.4 m beside the particle."""
import math

from liberatools.engine_tests import Effect, Record, Scene, cell, must

STEPS = (1, 10, 20, 40, 60)
scene = Scene(Effect('wf/collide-field.lfxp', manual_root=True, cpu={'cpu': cell('wf/collide-field.txt', 0, 0)}, gpu={'gpu': 0}))
for frame in range(1, STEPS[-1] + 1):
    scene.step()
    if frame in STEPS:
        scene.read(f'{frame}')
SCENES = {'ball': scene}


def check(records: dict[str, Record]) -> None:
    places = {}
    for when, read in records['ball'].reads.items():
        (one,), (other,) = read.cpu['cpu'].values(), read.gpu['gpu'].values()
        for side, particle in (('CPU', one), ('GPU', other)):
            x, y, z = particle.position
            must(math.dist((x, y, z), (0, 0, 0)) > 1.1 - 1e-3, f'step {when}, {side}: the particle is in the ball, at {particle.position}')
            beside = (x + .4, y, z)
            far = math.dist(beside, (0, 0, 0))
            wanted = (*(value / far for value in beside), far - 1)
            must(all(abs(a - b) < 1e-3 for a, b in zip(particle.color, wanted)), f'step {when}, {side}: the Field beside the particle is {particle.color}, not {wanted}')
        must(math.dist(one.position, other.position) < 2e-3, f'step {when}: the GPU is at {other.position}, the CPU at {one.position}')
        places[int(when)] = one.position
    must(places[10][0] == places[1][0] and places[40][0] > .5, f'the particle falls, then it bounces to the side: {places}')
