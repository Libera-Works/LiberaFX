"""Particles of a group inside a group live on when both groups are over, and the effect ends with them (docs/design/scoped-lifecycle.md).

The outer group lives 1 s, the inner one 2 s. At its start the inner one gives birth to three particles that live 4 s. After that the effect plays a second time."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

scene = Scene('hier-extra/nested-cpu-only-retention.lfxp', view=View(128, (0, 0, -100), (0, 0, 0), (0, 1, 0)), also=LIMITED)
for turn in ('first', 'again'):
    scene.step(180, rendered=True).read(f'{turn}, 3 s').picture(f'{turn}, 3 s').until_finished(turn, 120).step(4, rendered=True).read(f'{turn}, over').picture(f'{turn}, over').play()
SCENES = {'nested': scene.step()}


def check(records: dict[str, Record]) -> None:
    record = records['nested']
    lit = {name: sum(value > .1 for value in picture.bright()) for name, picture in record.pictures.items()}
    for turn in ('first', 'again'):
        must(record[f'{turn}, 3 s'].playing and lit[f'{turn}, 3 s'] > 0, f'{turn}: the particles are drawn 1 s after their group is over: {lit}')
        must(55 <= record.frames[turn] <= 65, f'{turn}: the effect ends with its particles after 4 s, not after {3 + record.frames[turn] / 60:.2f} s')
        must(not record[f'{turn}, over'].playing and lit[f'{turn}, over'] == 0, f'{turn}: nothing is left of it: {lit}')
