"""Every renderer is drawn inside a Spawnable Group, in two instances at once (#369, #378, #391, docs/design/root-as-spawnable.md).

The game spawns an instance 3 m left and one 3 m right. Seen from above, over a black ground that takes the decals, an instance is two columns, CPU at
x = -1 and GPU at x = 1, of cells of 2 m. Ribbons of the same Size are equally wide on both. Stop leaves nothing, and a second play looks the same."""
from liberatools.engine_tests import Picture, Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
ROWS = ('sprite', 'model', 'ribbon', 'decal', 'metaball', 'Effect node')
LATE = 30   # frames: the rows of GPU decals come back some frames later


def spawn(scene: Scene) -> Scene:
    return scene.step(1, seconds=0).signal('place', -3, 0, 0).signal('place', 3, 0, 0).step(LATE, rendered=True)


SCENES = {'groups': spawn(spawn(Scene('effect-node/scope-draws.lfxp', view=View(13, ground=True), also=('unreal.mobile',))).picture('first').stop().step(2, rendered=True).picture('stopped')
                          .play()).picture('again')}


def cells(picture: Picture) -> dict[str, float]:
    return {f'{side} {where} {row}': picture.drawn((left + column, 0, 5 - 2 * index), 1.6) for left, side in ((-3, 'left'), (3, 'right'))
            for column, where in ((-1, 'CPU'), (1, 'GPU')) for index, row in enumerate(ROWS)}


def check(records: dict[str, Record]) -> None:
    first, stopped, again = (cells(records['groups'].pictures[name]) for name in ('first', 'stopped', 'again'))
    for cell, part in first.items():
        if ' GPU ' in cell and not records['groups'].gpu_parts:
            must(part == 0, f'{cell} is left out: {part:.3f} of its cell')
            continue
        must(part > .04, f'{cell} is drawn: {part:.3f} of its cell')
        must(stopped[cell] == 0, f'Stop leaves nothing of {cell}: {stopped[cell]:.3f}')
        must(abs(again[cell] - part) < .02, f'{cell} looks the same when it is played again: {again[cell]:.3f}, {part:.3f}')
    for side in ('left', 'right') if records['groups'].gpu_parts else ():
        cpu, gpu = (first[f'{side} {where} ribbon'] for where in ('CPU', 'GPU'))
        must(abs(cpu - gpu) < .03, f'the {side} ribbons are equally wide: CPU {cpu:.3f}, GPU {gpu:.3f}')
