"""One effect hangs the chain of every lamp in the scene (#193, docs/design/shared-point-sets.md).

Three objects publish nine points each, with InvMass 0 at the hook; Constrain Points lets them fall. A lamp moves and its hook with it. A
lamp goes: its points read Alive 0 (size 0) for a moment, then they are gone, and the others hang on."""
from liberatools.engine_tests import Particle, Record, Scene, cell, distance, must

NAME, POINTS, SPACING, SIZE = 'SM_Chandelier/Chain', 9, .1, .06
LAMPS = {'A': (0, 3, 0), 'B': (3, 3.5, 1), 'C': (-2.5, 2.5, 2)}
AFTER = {'A': (0, 3.5, 0), 'C': LAMPS['C']}
APART = None   # which frame of the engine a source publishes in is up to the engine
scene = Scene('shared-chains/shared-chains.lfxp', cpu={'chain': cell('shared-chains/shared-chains.txt', 0, 1)})
for lamp, (x, y, z) in LAMPS.items():
    scene.publish(lamp, NAME, [(x + point * SPACING, y, z) for point in range(POINTS)], 'local', (x, y, z), {'InvMass': [(float(point > 0),) for point in range(POINTS)]})
SCENES = {'lamps': scene.step(60, rendered=True).read('hang').move_source('A', AFTER['A']).remove_source('B').step(31, rendered=True).read('grace')
          .step(150, rendered=True).read('gone')}


def chains(record: Record, when: str, lamps: dict[str, tuple]) -> dict[str, list[Particle]]:
    """The particles of each lamp; every particle must be within reach of a hook."""
    found: dict[str, list[Particle]] = {lamp: [] for lamp in lamps}
    for particle in record[when].cpu['chain'].values():
        if particle.position == (0, 0, 0) and particle.size[0] == 0:
            continue   # a place that no point holds
        near = min(lamps, key=lambda lamp: distance(particle.position, lamps[lamp]))
        must(distance(particle.position, lamps[near]) < (POINTS - 1) * SPACING * 1.1, f'{when}: the particle at {particle.position} belongs to no lamp')
        found[near].append(particle)
    return found


def check(records: dict[str, Record]) -> None:
    record = records['lamps']
    for lamp, particles in chains(record, 'hang', LAMPS).items():
        must(any(distance(particle.position, LAMPS[lamp]) < 2e-3 for particle in particles), f'{lamp}: no point is at the hook')
        fall = LAMPS[lamp][1] - min(particle.position[1] for particle in particles)
        must(fall > .5 * (POINTS - 1) * SPACING, f'{lamp}: the chain hangs only {fall} m below its hook')
    grace = chains(record, 'grace', {**AFTER, 'B': LAMPS['B']})
    must(any(distance(particle.position, AFTER['A']) < 2e-3 for particle in grace['A']), 'the hook does not follow its lamp')
    must(len(grace['B']) > 0 and all(particle.size[0] < 1e-6 for particle in grace['B']), f'the points of the lamp that went read Alive 0 for a moment: {[particle.size[0] for particle in grace["B"]]}')
    gone = chains(record, 'gone', AFTER)
    for lamp in AFTER:
        for when, particles in (('grace', grace[lamp]), ('gone', gone[lamp])):
            must(len(particles) > 0 and all(abs(particle.size[0] - SIZE) < 1e-5 for particle in particles), f'{when}: {lamp} does not hang on')
