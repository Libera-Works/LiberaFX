"""The decals of an effect in another Render View do not show to a camera of the game (#647, docs/site/decal-renderer.md)."""
from liberatools.engine_tests import Record, Scene, View, must

EVERY = 'a decal of this engine belongs to the scene, and no camera can leave it out (docs/site/decal-renderer.md)'
WITHOUT = {'unity': EVERY, 'unreal': EVERY}
SCENES = {name: Scene(f'draw-order/decal-{name}.lfxp', view=View(4, ground=True)).step(30, rendered=True).picture('end') for name in ('view', 'stack-green')}


def check(records: dict[str, Record]) -> None:
    light = {name: max(record.pictures['end'].at((.3, 0, .3))) for name, record in records.items()}
    must(light['stack-green'] > .25, f'the decal of the view Game is drawn: {light}')
    must(light['view'] < .05, f'the decal of the view Minimap is not: {light}')
