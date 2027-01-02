"""Particles bounce off an SDF Field with Collide Field, the same on the CPU and on the GPU, and a World Field node reads the Field at a place (#562).

Tests/WorldFieldTests.CollideField.cs: a particle falls on a ball of 1 m, 0.3 m beside its top, and on a Procedural Model, a box of 2 m (#513). The
place that it reads is 0.4 m beside it."""
import math

from liberatools.engine_tests import Effect, Record, Scene, cell, must

STEPS = (1, 10, 20, 40, 60)


def falling(name: str) -> Scene:
    scene = Scene(Effect(f'wf/{name}.lfxp', manual_root=True, cpu={'cpu': cell(f'wf/{name}.txt', 0, 0)}, gpu={'gpu': 0}))
    for frame in range(1, STEPS[-1] + 1):
        scene.step()
        if frame in STEPS:
            scene.read(f'{frame}')
    return scene


SCENES = {'ball': falling('collide-field'), 'model': falling('collide-model')}


def sides(records: dict[str, Record], name: str):
    """Each read: its step, and the particle of the CPU and of the GPU, which are at the same place."""
    for when, read in records[name].reads.items():
        (one,), (other,) = read.cpu['cpu'].values(), read.gpu['gpu'].values()
        must(math.dist(one.position, other.position) < 2e-3, f'{name}, step {when}: the GPU is at {other.position}, the CPU at {one.position}')
        yield int(when), (('CPU', one), ('GPU', other))


def check(records: dict[str, Record]) -> None:
    places = {}
    for when, both in sides(records, 'ball'):
        for side, particle in both:
            x, y, z = particle.position
            must(math.dist((x, y, z), (0, 0, 0)) > 1.1 - 1e-3, f'step {when}, {side}: the particle is in the ball, at {particle.position}')
            beside = (x + .4, y, z)
            far = math.dist(beside, (0, 0, 0))
            wanted = (*(value / far for value in beside), far - 1)
            must(all(abs(a - b) < 1e-3 for a, b in zip(particle.color, wanted)), f'step {when}, {side}: the Field beside the particle is {particle.color}, not {wanted}')
        places[when] = both[0][1].position
    must(places[10][0] == places[1][0] and places[40][0] > .5, f'the particle falls, then it bounces to the side: {places}')
    heights = {}
    for when, both in sides(records, 'model'):
        for side, particle in both:
            x, y, z = particle.position
            must(y > 1.1 - .04 and abs(x - .3) < .02, f'step {when}, {side}: on the flat top of the model the particle is at {particle.position}')
            wanted = (0, 1, 0, y - 1)
            must(all(abs(a - b) < .04 for a, b in zip(particle.color, wanted)), f'step {when}, {side}: the Field over the model is {particle.color}, not {wanted}')
        heights[when] = both[0][1].position[1]
    must(heights[10] < heights[1] and heights[60] < 1.5, f'the particle falls on the model and stays there: {heights}')
