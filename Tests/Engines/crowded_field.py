"""A World Field with more ribbon segments in reach than GPU particles read says so in the log, once (#559, docs/site/fields.md).

The Field of line-crowded reads a stream of 4200 particles as one ribbon; line-carry has the same GPU dust and short lines."""
from liberatools.engine_tests import Record, Scene, must

TEXT = 'ribbon segments in reach of one place'
SCENES = {name: Scene(f'wf/{name}.lfxp', gpu={'dust': 0}).step(60).read('end') for name in ('line-carry', 'line-crowded')}


def check(records: dict[str, Record]) -> None:
    for name, times in (('line-carry', 0), ('line-crowded', 1)):
        told = [text for text in records[name].told if TEXT in text]
        must(len(told) == times, f'{name}: the log says {times} times that there are too many segments: {records[name].told}')
