"""A Render Graph gives the same numbers on the CPU and on the GPU: the Particle ID, the random numbers, the noises, the ages, Remap, Even Directions and Color Ramp (#562, #464, #347, docs/design/cpu-gpu-parity.md).

Tests/RenderValuesFixture.cs: each row of squares shows one value as a grey, x = the ID of the particle from 1. The scope is born 0.5 s after the effect and lives for 2 s."""
import math

from liberatools.engine_tests import Record, Scene, View, cell, must

STEP, BEFORE, AFTER, PARTICLES = 1 / 60, 30, 36, 8
VIEW = View(22, (4.5, 9.5, -20), (4.5, 9.5, 0), (0, 1, 0), size=360)
KINDS = {'cpu': 'effect-node/render-values.lfxp', 'gpu': 'effect-node/render-values-gpu.lfxp'}
SCENES = {kind: Scene(file, view=VIEW).step(BEFORE).signal('go').step(AFTER, rendered=True).picture('end').fact('rows', 'effect-node/render-values.txt')
          for kind, file in KINDS.items()}


def shown(value: float) -> float:
    """A grey as the picture has it: the screen's curve."""
    value = min(max(value, 0), 1)
    return 12.92 * value if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055


def even(number: int, count: int) -> float:
    """The X of a direction of Even Directions on a sphere."""
    height = 1 - 2 * ((number + .5) / count % 1)
    return math.cos(number * (3 - math.sqrt(5)) * math.pi) * math.sqrt(1 - height * height)


def ramp(place: float) -> float:
    """The red of the Color Ramp of the fixture: 0.1, 0.9 in the middle, 0.3, smooth between them."""
    start, end, part = (.1, .9, place * 2) if place < .5 else (.9, .3, place * 2 - 1)
    return start + (end - start) * part * part * (3 - 2 * part)


def check(records: dict[str, Record]) -> None:
    names = [line.split() for line in records['cpu'].facts['rows'].splitlines()]
    pictures = {kind: [[record.pictures['end'].at((x + 1, row, 0))[0] for x in range(PARTICLES)] for row in range(len(names))] for kind, record in records.items()}
    effect, scope = (BEFORE + AFTER) * STEP, AFTER * STEP
    known = {'EffectAge.value': effect, 'EffectAge.real': effect, 'InstanceAge.value': scope, 'InstanceAge.real': scope, 'DeltaTime.value': STEP, 'InstanceNormalizedAge.value': scope / 2,
             'RemapWithoutWidth.value': .4}
    for row, (name, times, plus) in enumerate(names):
        cpu, gpu = (pictures[kind][row] for kind in KINDS)
        must(all(abs(a - b) < .012 for a, b in zip(cpu, gpu)), f'{name}: the greys on the GPU are {gpu}, on the CPU {cpu}')
        each = {'RenderParticle.id': [x + 1 for x in range(PARTICLES)], 'Remap.value': [.9 - .1 * x for x in range(PARTICLES)],
                'EvenDirections.value': [even(x + 1, PARTICLES) for x in range(PARTICLES)], 'ColorRamp.value': [ramp((x + 1) / PARTICLES) for x in range(PARTICLES)]}
        wanted = each.get(name) or ([known[name]] * PARTICLES if name in known else None)
        if wanted:
            greys = [shown(value * float(times) + float(plus)) for value in wanted]
            must(all(abs(a - b) < .025 for a, b in zip(cpu, greys)), f'{name}: the greys are {cpu}, not {greys}')
        else:
            must(max(cpu) - min(cpu) > .05, f'{name}: all particles have the same grey: {cpu}')
