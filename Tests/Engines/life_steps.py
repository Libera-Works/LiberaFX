"""A life of n whole steps ends in step n, on the CPU and on the GPU (#562).

Particle n lives n steps, a time that a float mostly cannot hold."""
from liberatools.engine_tests import Record, Scene, must

FRAMES = 250
scene = Scene('spread-births/life-steps.lfxp', manual_root=True, cpu=('cpu',), gpu={'gpu': 0})
for frame in range(FRAMES):
    scene.step().read(str(frame), only_ids=True)
SCENES = {'lives': scene}


def check(records: dict[str, Record]) -> None:
    before = 0
    ends = 0
    for frame in range(FRAMES):
        living = len(records['lives'][str(frame)].same_living('cpu', 'gpu', f'frame {frame}: '))
        if before and living < before:
            must(living == before - 1, f'frame {frame}: {before - living} particles ended in one step')
            ends += 1
        before = living
    must(ends >= 239 and before == 0, f'{ends} lives ended, {before} are left')
