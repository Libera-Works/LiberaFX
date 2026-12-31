"""Emit from Shape gives the same Position, Normal and Location on the GPU as on the CPU (#562).

Tests/ShapeNormalFixture.cs says what the particles of the cards show: on a cone and in it, and in a sphere."""
from liberatools.engine_tests import Record, Scene, cell, must

CASES = 4
SCENES = {'shapes': Scene('effect-node/shape-normal.lfxp', gpu={f'gpu {number}': 11 + number for number in range(CASES)},
                          cpu={f'cpu {number}': cell('effect-node/shape-normal.txt', number, 1) for number in range(CASES)}).step(3).read('end')}


def check(records: dict[str, Record]) -> None:
    read = records['shapes'].reads['end']
    for number in range(CASES):
        (one,), (other,) = read.cpu[f'cpu {number}'].values(), read.gpu[f'gpu {number}'].values()
        for what in ('position', 'color'):
            cpu, gpu = getattr(one, what), getattr(other, what)
            must(all(abs(a - b) < 1e-4 for a, b in zip(cpu, gpu)), f'case {number}: the {what} on the GPU is {gpu}, on the CPU {cpu}')
        length = sum(value * value for value in one.color[:3]) ** .5
        must(abs(length - 1) < 1e-3, f'case {number}: the normal has the length {length}')
        must(one.color[3] == 0 if number > 1 else abs(one.color[3] - one.color[0]) < 1e-5, f'case {number}: at the Location the normal is {one.color[3]}, not {one.color[0]}')
