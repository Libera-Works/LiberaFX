"""A Render Graph gives the same numbers on the CPU and on the GPU: the Particle ID, the random numbers, the noises, the ages and Remap (#562, #464, docs/design/cpu-gpu-parity.md).

Tests/RenderValuesFixture.cs: each row of squares shows one value as a grey, x = the ID of the particle from 1. The scope is born 0.5 s after the effect and lives for 2 s."""
from liberatools.engine_tests import Record, Scene, View, cell, must

STEP, BEFORE, AFTER, PARTICLES = 1 / 60, 30, 36, 8
VIEW = View(20, (4.5, 8.5, -20), (4.5, 8.5, 0), (0, 1, 0), size=360)
KINDS = {'cpu': 'effect-node/render-values.lfxp', 'gpu': 'effect-node/render-values-gpu.lfxp'}
SCENES = {kind: Scene(file, view=VIEW).step(BEFORE).signal('go').step(AFTER, rendered=True).picture('end').fact('rows', 'effect-node/render-values.txt')
          for kind, file in KINDS.items()}


def shown(value: float) -> float:
    """A grey as the picture has it: the screen's curve."""
    value = min(max(value, 0), 1)
    return 12.92 * value if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055


def check(records: dict[str, Record]) -> None:
    names = [line.split() for line in records['cpu'].facts['rows'].splitlines()]
    pictures = {kind: [[record.pictures['end'].at((x + 1, row, 0))[0] for x in range(PARTICLES)] for row in range(len(names))] for kind, record in records.items()}
    effect, scope = (BEFORE + AFTER) * STEP, AFTER * STEP
    known = {'EffectAge.value': effect, 'EffectAge.real': effect, 'InstanceAge.value': scope, 'InstanceAge.real': scope, 'DeltaTime.value': STEP, 'InstanceNormalizedAge.value': scope / 2,
             'RemapWithoutWidth.value': .4}
    for row, (name, times, plus) in enumerate(names):
        cpu, gpu = (pictures[kind][row] for kind in KINDS)
        must(all(abs(a - b) < .012 for a, b in zip(cpu, gpu)), f'{name}: the greys on the GPU are {gpu}, on the CPU {cpu}')
        each = {'RenderParticle.id': [x + 1 for x in range(PARTICLES)], 'Remap.value': [.9 - .1 * x for x in range(PARTICLES)]}
        wanted = each.get(name) or ([known[name]] * PARTICLES if name in known else None)
        if wanted:
            greys = [shown(value * float(times) + float(plus)) for value in wanted]
            must(all(abs(a - b) < .025 for a, b in zip(cpu, greys)), f'{name}: the greys are {cpu}, not {greys}')
        else:
            must(max(cpu) - min(cpu) > .05, f'{name}: all particles have the same grey: {cpu}')
