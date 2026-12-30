"""What happens to GPU particles are points for others: deaths, Emit Event, broken links (#175, #193, #347, docs/design/event-points.md).

16 Sparks at (0.25 i - 2, 1, 0) fire Emit Event from 0.1 s on and die at 0.2 + 0.01 i s; those of an even i fire it as Glitter, with
their Velocity. Four Pairs snap their link at 0.25 s. The GPU's copies stand where the points say, and CPU systems are born on the points
that come back. Of every frame the published words are compared with those that Core makes of the same particles (Published)."""
from liberatools.engine_tests import Record, Scene, distance, must

SPARKS, FRAMES = 16, 90
DEATHS, EMITTED, LINKS = 1, 2, 4   # the kinds, in the lowest byte of events; the next one says which name
APART = None   # when the points come back is up to the engine
scene = Scene('point-set/gpu-event-points.lfxp', manual_root=True, names='point-set/gpu-event-points.nodes.txt', cpu=('Echo', 'Linkecho'),
              gpu={'Sparks': 64, 'Copy': 16, 'Pairs': 8, 'Linkcopy': 4, 'Glitter': 2}, published=('Sparks', 'Pairs'))
for frame in range(FRAMES):
    scene.step(rendered=True).read(str(frame))
SCENES = {'all': scene}


def spark(position: tuple, height: float = 1) -> int:
    index = round((position[0] + 2) / .25)
    must(0 <= index < SPARKS and distance(position, (.25 * index - 2, height, 0)) < 1e-4, f'the point {position} is on no spark')
    return index


def check(records: dict[str, Record]) -> None:
    record = records['all']
    died, glittered, snapped, emitted, link_echoes = [], [], [], 0, 0
    for frame in range(FRAMES):
        read = record[str(frame)]
        sets = {(item.events & 255, item.events >> 8 & 255 != 0): item for item in read.published['Sparks']}
        must(sets.keys() == {(DEATHS, False), (EMITTED, False), (EMITTED, True)}, f'the Sparks publish {sets.keys()}')
        deaths, emits, glitter = sets[DEATHS, False], sets[EMITTED, False], sets[EMITTED, True]
        died += [spark(point[0]) for point in deaths.points]
        emitted += len(emits.points)
        for point in glitter.points:
            index = spark(point[0])
            must(index % 2 == 0 and distance(point[6], (0, 0, 1e-5 * (index + 1))) < 1e-7, f'frame {frame}: Glitter of spark {index} with the Velocity {point[6]}')
            glittered.append(index)
        links, = read.published['Pairs']
        must(links.events == LINKS and links.capacity == 64, f'the Pairs publish {links.events}, with room for {links.capacity}')
        for position, _, _, stretch, rest, _, a, b in links.points:
            pair = round(position[2] / .5)
            must(0 <= pair < 4 and distance(position, (.25, 0, .5 * pair)) < 1e-3 and abs(stretch[0] - 4) < 1e-2 and abs(rest[0] - .1) < 1e-4
                 and (a[0], b[0]) == (2 * pair + 1, 2 * pair + 2), f'frame {frame}: the link at {position}, stretch {stretch[0]}, rest {rest[0]}, ends {a[0]} and {b[0]}')
            snapped.append(pair)
        link_echoes = max(link_echoes, len(read.cpu['Linkecho']))
    must(sorted(died) == list(range(SPARKS)), f'every spark dies once: {sorted(died)}')
    must(set(glittered) == set(range(0, SPARKS, 2)) and emitted > len(glittered) and emitted >= SPARKS, f'{emitted} Emit Events, those of {sorted(set(glittered))} as Glitter')
    must(sorted(snapped) == list(range(4)), f'every link breaks once: {sorted(snapped)}')
    must(deaths.handed_over > 0 and emits.queued == 0, f'only the deaths come back to the CPU: {deaths.handed_over} times, the Emit Events are asked for {emits.queued} times')
    must(len(read.cpu['Echo']) > 0, 'nothing is born on the deaths')
    must(links.handed_over > 0 and link_echoes > 0, f'the links come back {links.handed_over} times, {link_echoes} are born on them')
    spark(read.gpu['Copy'][1].position, 2)
    x, y, z = read.gpu['Glitter'][1].position
    must(abs(x) < 1e-3 and abs(y) < 1e-3 and abs(z % 2 - 1) < 1e-2, f'the copy of the Glitter stands at {(x, y, z)}')
    for pair in range(4):
        at = read.gpu['Linkcopy'][pair + 1].position
        must(distance(at, (2 * pair + 1, 2 * pair + 2, 4)) < 1e-2, f'the copy of link {pair} reads the ends and the stretch {at}')
