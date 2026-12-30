"""A pushed particle comes back to a Home that moves, on the CPU and on the GPU (#197).

Each side has a calm and a pushed particle whose Home drifts on the same curl noise; a Spring pulls each to its Home. The push lasts from
0.5 to 1 s."""
from liberatools.engine_tests import Record, Scene, distance, must

BIRTH = (0, 1, 0)
SCENES = {'pair': Scene('moving-home/moving-home.lfxp', manual_root=True, cpu=('cpu-calm', 'cpu-pushed'), gpu={'gpu-calm': 0, 'gpu-pushed': 0})
          .step(54).read('push').step(450).read('end')}


def check(records: dict[str, Record]) -> None:
    record = records['pair']
    for side in ('cpu', 'gpu'):
        places = {}
        for when in ('push', 'end'):
            systems = getattr(record[when], side)
            must(all(len(systems[f'{side}-{role}']) == 1 for role in ('calm', 'pushed')), f'{when}: one particle in each system of the {side}')
            places[when] = [next(iter(systems[f'{side}-{role}'].values())).position for role in ('calm', 'pushed')]
        must(distance(*places['push']) > .1, f'{side}: the push moves the particle only {distance(*places["push"])} m off the calm path')
        must(distance(*places['end']) < .005, f'{side}: the pushed particle is still {distance(*places["end"])} m off the calm path')
        must(distance(places['end'][0], BIRTH) > .5, f'{side}: Home has not moved: {places["end"][0]}')
