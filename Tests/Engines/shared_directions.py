"""Velocities, directions, turns and lengths that the engine publishes arrive in the axes and metres of the effect (#367).

Six arrows, read by an effect on a turned and scaled owner: each particle is where the fixture (Tests, SharedChandelier) says."""
from liberatools.engine_tests import Record, Scene, cell, distance, must

NAME, OWNER, RADIUS = 'Hero/Arrows', (4, 5, 6), .25
TURN, ABOUT = 70.528779365509308, (-1, 0, -1)   # forward (1, 2, 2) / 3, up (2, 1, -2) / 3
ARROWS = [((1, 2, -3), (3, 0, 0), (0, 1, 0)), ((2, 2, -2.5), (-3, 0, 0), (0, -1, 0)), ((3, 2, -2), (0, 3, 0), (0, 0, 1)),   # place, velocity, normal
          ((4, 2, -1.5), (0, -3, 0), (0, 0, -1)), ((5, 2, -1), (0, 0, 3), (1, 0, 0)), ((6, 2, -.5), (0, 0, -3), (-1, 0, 0))]
TARGETS = [(32 / 3, 76 / 3, 31 / 3), (17 / 3, 16 / 3, 65 / 6), (29 / 3, 55 / 3, 64 / 3), (32 / 3, 37 / 3, 11 / 6), (65 / 3, 46 / 3, 46 / 3), (8 / 3, 46 / 3, 59 / 6)]
SCENES = {'arrows': Scene('shared-chandelier/shared-directions.lfxp', position=OWNER, turn=TURN, about=ABOUT, scale=(2, 3, .5),
                          cpu={'arrows': cell('shared-chandelier/shared-directions.txt', 0, 1)})
          .publish('arrows', NAME, [place for place, _, _ in ARROWS], 'world', attributes={
              'Velocity': [velocity for _, velocity, _ in ARROWS], 'Normal': [normal for _, _, normal in ARROWS],
              'Rotation': [(TURN, *ABOUT)] * 6, 'Radius': [(RADIUS,)] * 6})
          .step(40, rendered=True).read('end')}
APART = None   # which frame of the engine a source publishes in is up to the engine


def check(records: dict[str, Record]) -> None:
    found = set()
    for particle in records['arrows']['end'].cpu['arrows'].values():
        at = tuple(a + b for a, b in zip(particle.position, OWNER))
        near = [index for index, target in enumerate(TARGETS) if distance(at, target) < 2e-3]
        must(len(near) == 1, f'the particle at {at} is where no arrow points')
        must(abs(particle.size[0] - RADIUS) < 1e-5, f'the radius arrives in metres, not as {particle.size[0]}')
        found.update(near)
    must(len(found) == 6, f'only the arrows {sorted(found)} have a particle')
