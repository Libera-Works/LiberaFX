"""The death of a GPU particle gives birth to others on the GPU (#212, docs/design/gpu-event-spawn.md), and not after Finish (#290).

8 rockets (x = 0.5 i - 1.75) rise with 2 m/s and die at 0.3 + 0.05 i s; each death makes 24 sparks at its place. A Spawnable Group that
starts once must give the same numbers."""
from liberatools.engine_tests import Record, Scene, distance, must

ROCKETS, SPARKS = 8, 24
SLOTS = {'sparks': 512}
AT = (10, 26, 27, 28)   # rockets die every third step from 0.3 s on: one of three steps in a row has deaths that wait


def fireworks(name: str) -> Scene:
    return Scene(f'point-set/{name}.lfxp', manual_root=True, gpu=SLOTS).step(90).read('burst')


def rockets(name: str) -> Scene:
    return Scene(f'finish/{name}.lfxp', names='finish/finish.txt', gpu=SLOTS)


SCENES = {'root': fireworks('gpu-fireworks'), 'group': fireworks('gpu-fireworks-group'),
          'by itself': rockets('finish-gpu-rockets-auto').step(60).read('burst').until_finished('rest', 240),
          **{f'finish {at}': rockets('finish-gpu-rockets').step(at).read('before').finish().step(40).read('after') for at in AT}}


def check(records: dict[str, Record]) -> None:
    for name in ('root', 'group'):
        read = records[name]['burst']
        counted, sparks = read.births['sparks'], read.gpu['sparks'].values()
        must((counted.events, counted.births, counted.dropped) == (ROCKETS, ROCKETS * SPARKS, 0), f'{name}: {ROCKETS} deaths, {ROCKETS * SPARKS} births, none dropped: {counted}')
        must(len(sparks) == ROCKETS * SPARKS, f'{name}: {len(sparks)} sparks live')
        for rocket in range(ROCKETS):
            group = [one.position for one in sparks if round((one.position[0] + 1.75) / .5) == rocket]
            must(len(group) == SPARKS and all(distance(at, group[0]) < 1e-5 for at in group), f'{name}: {SPARKS} sparks at one place for rocket {rocket}: {len(group)}')
            x, y = .5 * rocket - 1.75, 2 * (.3 + .05 * rocket)
            must(abs(group[0][0] - x) < 1e-4 and abs(group[0][1] - y) < .05, f'{name}: rocket {rocket} died at {group[0]}, not at ({x}, {y})')

    for at in AT:
        before, after = (records[f'finish {at}'][when].births['sparks'].births for when in ('before', 'after'))
        must(before == after < ROCKETS * SPARKS and (before == 0) == (at == 10), f'Finish after step {at}: {before} sparks were born, 40 steps later {after}')
        must(records[f'finish {at}']['after'].playing, f'Finish after step {at} waits for what lives')
    ending = records['by itself']
    must(ending['burst'].births['sparks'].births == ROCKETS * SPARKS, f'an effect that ends by itself still bursts: {ending["burst"].births["sparks"]}')
    must(242 <= 60 + ending.frames['rest'] <= 247, f'and waits for the sparks: {60 + ending.frames["rest"]} steps')
