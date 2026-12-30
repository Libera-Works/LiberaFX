"""A Constraint System holds the links between GPU particles, its pins and its shapes (#108, #193).

Every particle is born in one burst, so particle n is the n-th; links are 0.1 m long. docs/design/constraints.md."""
from liberatools.engine_tests import Particle, Record, Scene, distance, must

LINK = .1


def play(name: str, frames: int) -> Scene:
    return Scene(f'gpu-constraint/gpu-constraint-{name}.lfxp', manual_root=True, gpu={'gpu': 0}).step(frames).read('end')


SCENES = {'rope': play('rope', 120), 'cloth': play('cloth', 120), 'break': play('break', 11), 'rules': play('rules', 30),
          'ball': play('ball', 120), 'two': play('two', 120)}
COUNTS = {'rope': 32, 'cloth': 64, 'break': 8, 'rules': 5, 'ball': 8, 'two': 8}


def check(records: dict[str, Record]) -> None:
    all_of = {}
    for name, count in COUNTS.items():
        living = records[name]['end'].gpu['gpu']
        must(all(key in living for key in range(1, count + 1)), f'{name}: only {sorted(living)} of {count} live')
        all_of[name] = [living[key] for key in range(1, count + 1)]

    def pinned(name: str, index: int, place: tuple) -> None:
        must(distance(all_of[name][index].position, place) < 1e-4, f'{name}: pin {index} left {place}: {all_of[name][index].position}')

    def links(name: str, pairs: list[tuple[int, int]], most: float) -> None:
        worst = max(abs(distance(all_of[name][a].position, all_of[name][b].position) - LINK) / LINK for a, b in pairs)
        must(worst < most, f'{name}: a link is {worst:.1%} off its length, more than {most:.0%}')

    rope: list[Particle] = all_of['rope']   # 4 strands of 8, 0.5 m apart in Z
    for strand in range(4):
        pinned('rope', strand * 8, (0, 0, strand * .5))
        must(rope[strand * 8 + 7].position[1] < -.3, f'rope: end {strand} does not hang: {rope[strand * 8 + 7].position}')
    links('rope', [(strand * 8 + link, strand * 8 + link + 1) for strand in range(4) for link in range(7)], .08)
    must(abs(rope[7].position[2] - rope[8].position[2]) > .4, 'rope: two strands joined')

    for column in range(8):   # 8 x 8, the upper row is pinned
        pinned('cloth', column, (column * LINK, 0, 0))
    links('cloth', [(at, at + 1) for at in range(64) if at % 8 < 7] + [(at, at + 8) for at in range(56)], .12)

    for pair in range(4):   # the second of each is pushed along X from step 3
        pinned('break', pair * 2, (0, 0, pair * .5))
        must(abs(all_of['break'][pair * 2 + 1].position[0] - 1) < 1e-3, f'break: pair {pair} did not break: {all_of["break"][pair * 2 + 1].position}')

    pinned('rules', 0, (0, 0, 0))   # 4 substeps; the last particle has no link
    links('rules', [(0, 1), (1, 2), (2, 3)], .08)
    lone = all_of['rules'][4]
    must(distance(lone.velocity, (1, 0, 0)) < 1e-4 and .45 < lone.position[0] < .55, f'rules: the one without a link drifts at 1 m/s: {lone}')

    chain = [(at - 1, at) for at in range(1, 8)]
    pinned('ball', 0, (0, 0, 0))   # falls over a sphere of 0.15 m at (0.2, -0.3, 0), collides 0.02 m off it
    nearest = min(distance(one.position, (.2, -.3, 0)) for one in all_of['ball'][1:]) - .17
    must(-1e-3 < nearest < 1e-2, f'ball: the rope is {nearest} m off the ball')
    links('ball', chain, .08)

    pinned('two', 0, (0, 0, 0))   # and a second Constraint below, whose plane is a floor at -0.4
    lowest = min(one.position[1] for one in all_of['two'][1:])
    must(lowest > -.4005 and all_of['two'][7].position[1] < -.39, f'two: the floor holds the end: {all_of["two"][7].position}, lowest {lowest}')
    links('two', chain, .1)
