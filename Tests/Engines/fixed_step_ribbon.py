"""Between two fixed steps the GPU draws its ribbons where it draws the particles, and the simulation stays the same (#277, docs/design/time-determinism.md).

An effect of 60 steps a second plays at 144 frames a second. One GPU system is drawn as a Chain, a Trail, a Shortest Path and a Custom Topology; its
Chain is also a Point Set that a second system reads. With Render Interpolation every point of a line is a particle as it is drawn (of a trail the
newest point), as many points and lines are joined as without, and both systems and the published Point Set are the same to the bit."""
from liberatools.engine_tests import Effect, Record, Scene, Topology, distance, must

DRAWS = ('chain', 'trail', 'shortestPath', 'custom', 'published')   # in the order of fixed-step-ribbon.txt
BORN = 33   # 3 at once and 30 a second for a second
TRAILS = BORN - 1   # the one of the last step has no strip yet
SCENES = {name: Scene(Effect('fixed-step/fixed-step-ribbon.lfxp', manual_root=True, gpu={'ribbons': 64, 'reader': 0}, topologies=('ribbons',), published=('ribbons',),
                             interpolate=name == 'between')).step(144, seconds=1 / 144).step(1, seconds=1 / 240).read('end') for name in ('steps', 'between')}


def close(place: tuple, places: list[tuple]) -> bool:
    return any(distance(place, other) < 1e-5 for other in places)


def check(records: dict[str, Record]) -> None:
    plain, between = records['steps']['end'], records['between']['end']
    must(0 < between.effects[0].blend < 1, f'the frame lies between two steps: {between.effects[0].blend}')
    must(len(plain.gpu['ribbons']) == BORN and between.gpu == plain.gpu, f'{len(plain.gpu["ribbons"])} particles, and both systems are the same to the bit')
    one, other = plain.published['ribbons'][0], between.published['ribbons'][0]
    must(len(one.points) == BORN and one.points == other.points and one.lines == other.lines, f'the published line has {len(one.points)} points, the same to the bit')
    last, drawn = [particle.position for particle in plain.gpu['ribbons'].values()], between.blended['ribbons']
    still = sum(close(place, last) for place in drawn)
    must(still <= 1, f'every particle but the newest is drawn between its last two places: {still} are where the step has put them')
    must(len(plain.topologies['ribbons']) == len(DRAWS) == len(between.topologies['ribbons']), 'five lines are joined')

    def follows(rule: str, line: Topology, particles: list[tuple]) -> None:
        if rule == 'trail':
            count = sum(close(particle, line.places) for particle in particles)
            must(count == TRAILS, f'{rule}: {count} of {TRAILS} particles have the newest point of their trail')
        else:
            count = sum(close(place, particles) for place in line.places)
            must(count == line.points, f'{rule}: {count} of {line.points} points are particles')

    for rule, off, on in zip(DRAWS, plain.topologies['ribbons'], between.topologies['ribbons']):
        must(off.points > 10 and (on.points, on.segments) == (off.points, off.segments), f'{rule}: {on.points} points and {on.segments} lines, without interpolation {off.points} and {off.segments}')
        if rule == 'published':
            must(on.places == off.places, 'the published line stays where the last step has put it')
        else:
            follows(rule, off, last)
            follows(rule, on, drawn)
