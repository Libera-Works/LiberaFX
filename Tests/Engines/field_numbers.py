"""The game drives the Radius and the Strength of a Field during play; particles of the CPU and of the GPU read it (docs/design/field-inputs.md).

Tests/WorldFieldTests.NumbersFixture.cs: a particle stands 1 m beside the Field; Color = (Force x, Influence, Distance). A Field has the numbers of the
last finished step: it acts exactly one step later than a node gets them (HeardReach, HeardPower), the same in every engine. One change each step."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

VALUES = ('HeardReach', 'HeardPower')
STEPS = 16
scene = Scene(Effect('wf/field-numbers.lfxp', manual_root=True, values=VALUES, cpu={'cpu': cell('wf/field-numbers.txt', 0, 0)}, gpu={'gpu': 0}))
scene.step().read('0')
for step in range(1, STEPS):
    # Both change each step; for four steps in a row they stay, so that an answer that comes late is seen too.
    if not 6 <= step < 10:
        scene.set('Reach', 2 + step % 5).set('Power', 1 + step * .5)
    scene.step().read(str(step))
SCENES = {'driven': scene}


def check(records: dict[str, Record]) -> None:
    reads = [records['driven'][str(step)] for step in range(STEPS)]
    heard = [tuple(read.effects[0].values[name][0] for name in VALUES) for read in reads]
    must(heard[0] == (4, 2) and heard[1] == (3, 1.5) and len(set(heard)) > 8, f'a node gets the numbers of the game in the same step: {heard}')
    for side in ('cpu', 'gpu'):
        seen = []
        for step in range(2, STEPS):
            (particle,) = getattr(reads[step], side)[side].values()
            seen.append(tuple(particle.color))
            reach, power = heard[step - 1]
            influence = 1 - 1 / reach
            must(abs(particle.color[1] - influence) < 1e-3 and abs(abs(particle.color[0]) - power * influence) < 2e-3 * power and abs(particle.color[2] - 1) < 1e-3,
                 f'{side}, step {step}: the Field gives {particle.color}, and the numbers of the step before are a Radius of {reach} and a Strength of {power}')
        must(len(set(seen)) > 8, f'{side}: the Field changes: {seen}')
