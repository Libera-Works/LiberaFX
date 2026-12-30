"""Particles stay until the effect ends, and Finish plays the rest of their life (#465).

Two CPU and two GPU systems whose particles stay (the Age stops at 0.6 and at 1 of the Lifetime) play beside a pair whose particles go.
Particle n lives 0.05 + 0.05 n s; its Color is (Age, Age / Lifetime, Lifetime)."""
from liberatools.engine_tests import Read, Record, Scene, must

SCENES = {'stay': Scene('particle-stay/particle-stay.lfxp', cpu=('cpu-part', 'cpu-full', 'cpu-short'), gpu={'gpu-part': 8, 'gpu-full': 16, 'gpu-short': 32})
          .step(40).read('staying').finish().step(5).read('finishing').until_finished('rest', 55)}


def life(key: int) -> float:
    return .05 + .05 * key


def ages(read: Read, role: str) -> dict[int, float]:
    pairs = read.same_living(f'cpu-{role}', f'gpu-{role}')
    for key, (cpu, gpu) in pairs.items():
        must(abs(cpu.color[0] - gpu.color[0]) < 1e-4 and gpu.color[1] < 1, f'{role}: the Age of particle {key}: CPU {cpu.color}, GPU {gpu.color}')
    return {key: cpu.color[0] for key, (cpu, _) in pairs.items()}


def check(records: dict[str, Record]) -> None:
    record = records['stay']
    for role, stop in (('part', .6), ('full', 1)):
        found = ages(record['staying'], role)
        must(len(found) == 8, f'{role}: {len(found)} of 8 particles stay')
        for key, age in found.items():
            must(abs(age - stop * life(key)) < 1e-4, f'{role}: the Age of particle {key} stops at {age}, not at {stop * life(key)}')
    must(not ages(record['staying'], 'short'), 'without the setting they go')
    rest = ages(record['finishing'], 'part')
    must(len(rest) == 5 and record['finishing'].playing, f'after Finish the rest of the life plays: {len(rest)} live')
    for key, age in rest.items():
        must(abs(age - .6 * life(key) - 5 / 60) < 1e-4, f'the Age of particle {key} goes on to {age}')
    must(not ages(record['finishing'], 'full'), 'with the stop at 1 nothing is left to play')
    frames = 5 + record.frames['rest']
    must(26 <= frames <= 32, f'Finish waits for the longest life a GPU particle can have, 0.45 s: {frames} frames')
