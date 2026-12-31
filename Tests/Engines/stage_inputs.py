"""A card on the GPU reads the same values of the Effect Graph as one on the CPU, those of each step and of each effect (#562, docs/design/cpu-gpu-parity.md
section 3).

Three effects whose owners move apart. Tests/StageInputFixture.cs says what a particle does with the values. Two fixed steps in a frame."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

STARTS = ((1, 0, 0), (0, 2, -1), (-3, 1, 2))
MOVES = ((.1, 0, 0), (0, -.2, 0), (.05, 0, .3))
scene = Scene(*(Effect('effect-node/stage-inputs.lfxp', manual_root=True, position=start, interpolate=False, gpu={f'gpu {number}': 0},
                       cpu={f'cpu {number}': cell('effect-node/stage-inputs.txt', 0, 1)}) for number, start in enumerate(STARTS)))
for frame in range(1, 13):
    for of, move in enumerate(MOVES):
        scene.place(tuple(a + b * frame for a, b in zip(STARTS[of], move)), of=of)
    scene.step()
    if frame in (1, 3, 12):
        scene.read(f'{frame}')
SCENES = {'three': scene}


def check(records: dict[str, Record]) -> None:
    seen = set()
    for when, read in records['three'].reads.items():
        for number in range(len(STARTS)):
            (one,), (other,) = read.cpu[f'cpu {number}'].values(), read.gpu[f'gpu {number}'].values()
            for what in ('position', 'color', 'size'):
                cpu, gpu = getattr(one, what), getattr(other, what)
                must(all(abs(a - b) < 1e-4 for a, b in zip(cpu, gpu)), f'frame {when}, effect {number}: the {what} on the GPU is {gpu}, on the CPU {cpu}')
            must(one.size[1] == (2 if int(when) > 6 else 1), f'frame {when}: the Bool gives the height {one.size[1]}')
            seen.add(tuple(round(value, 3) for value in one.color))
    must(len(seen) == 9, f'the values differ between the effects and the frames: {seen}')
