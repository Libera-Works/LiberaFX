"""A World Field that does not read all of its ribbons says so in the log, once (#559, docs/site/fields.md).

line-crowded: a stream of 4200 particles read as one ribbon, more segments in reach than GPU particles read. line-dropped: 24 lines that
get a point a frame, more than the 4096 points of a Derived Field after 171 frames. line-carry stays below both limits."""
from liberatools.engine_tests import Record, Scene, must

CROWDED, DROPPED = 'ribbon segments in reach of one place', 'takes at most 4096 points'
SCENES = {
    'line-carry': Scene('wf/line-carry.lfxp', gpu={'dust': 0}).step(60).read('end'),
    'line-crowded': Scene('wf/line-crowded.lfxp', gpu={'dust': 0}).step(60).read('end'),
    'line-dropped': Scene('wf/line-dropped.lfxp').step(220).read('end'),
}


def check(records: dict[str, Record]) -> None:
    for name, expected in (('line-carry', (0, 0)), ('line-crowded', (1, 0)), ('line-dropped', (0, 1))):
        told = records[name].told
        times = tuple(sum(words in text for text in told) for words in (CROWDED, DROPPED))
        must(times == expected, f'{name}: the log says {times} times that segments are too many and points are left out, not {expected}: {told}')
