"""Read Particle By ID gives the same on the GPU as on the CPU (#562): the other particle as it was before the step, and nothing of a dead one.

Tests/ReadByIdFixture.cs says what a particle shows of the ones before it. The places of the GPU's particles are used again and again meanwhile."""
from liberatools.engine_tests import Record, Scene, cell, must

READS = (1, 2, 5, 20)
scene = Scene('effect-node/read-by-id.lfxp', gpu={f'gpu {number}': 11 + number for number in range(2)}, interpolate=False,
              cpu={f'cpu {number}': cell('effect-node/read-by-id.txt', number, 1) for number in range(2)})
for frame in range(1, READS[-1] + 1):
    scene.step()
    if frame in READS:
        scene.read(f'{frame}')
SCENES = {'chain': scene}


def check(records: dict[str, Record]) -> None:
    for when, read in records['chain'].reads.items():
        for number in range(2):
            ones, others = (sorted(side.values(), key=lambda item: (item.color[2], item.position)) for side in (read.cpu[f'cpu {number}'], read.gpu[f'gpu {number}']))
            must(len(ones) == len(others) and ones, f'step {when}, card {number}: {len(others)} particles on the GPU, {len(ones)} on the CPU')
            for one, other in zip(ones, others):
                for what in ('position', 'color', 'size'):
                    cpu, gpu = getattr(one, what), getattr(other, what)
                    must(all(abs(a - b) < 1e-3 for a, b in zip(cpu, gpu)), f'step {when}, card {number}: the {what} on the GPU is {gpu}, on the CPU {cpu}')
            if when == '20':
                found = {round(one.color[0]) for one in ones}
                must(found == {0, 1}, f'card {number}: some find the one before them and some do not: {found}')
                must({round(one.size[1]) for one in ones} == {1, 2}, f'card {number}: the oldest particles have none five before them')
