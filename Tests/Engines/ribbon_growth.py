"""A CPU ribbon is drawn whole in every frame, also in its first one and when it outgrows its mesh (docs/site/ribbon-renderer.md).

A fountain whose particles leave trails, from its start. Every second frame is drawn twice, and both pictures are the same."""
from liberatools.engine_tests import Record, Scene, View, must

MOMENTS = 30
scene = Scene('topo/trail.lfxp', view=View(6, (0, 1, -7), (0, 1, 0), (0, 1, 0), size=200))
for moment in range(MOMENTS):
    scene.step(2, rendered=True).picture(f'{moment} first').step(1, seconds=0, rendered=True).picture(f'{moment} again')
SCENES = {'trails': scene}


def check(records: dict[str, Record]) -> None:
    pictures = records['trails'].pictures
    lit = []
    for moment in range(MOMENTS):
        first, again = (sum(value > .02 for value in pictures[f'{moment} {when}'].bright()) for when in ('first', 'again'))
        must(first == again, f'frame {2 * moment + 2}: {first} pixels of the ribbon are drawn, and {again} when the same moment is drawn again')
        lit.append(first)
    must(lit[-1] > 300 and lit[-1] > lit[2], f'the trails grow: {lit} pixels')
