"""The start step gives birth to a burst, and every frame moves it by exactly one step (#224).

One CPU and one GPU system burst 8 particles at (0, 1, 0); they fly along X at 1 m/s. docs/design/time-determinism.md, "Start step"."""
from liberatools.engine_tests import Record, Scene, distance, must

FRAMES = 3
scene = Scene('spawn-timing/spawn-timing.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0}).read('0')
for frame in range(1, FRAMES + 1):
    scene.step().read(str(frame))
SCENES = {'burst': scene}


def check(records: dict[str, Record]) -> None:
    for frame in range(FRAMES + 1):
        read = records['burst'][str(frame)]
        for side, particles in (('CPU', read.cpu['cpu']), ('GPU', read.gpu['gpu'])):
            must(len(particles) == 8, f'frame {frame}: the {side} has {len(particles)} particles, not 8')
            worst = max(distance(particle.position, (frame / 60, 1, 0)) for particle in particles.values())
            must(worst < 1e-4, f'frame {frame}: a particle of the {side} is {worst:g} m from its place')
