"""A model that is mirrored shows its outside, whether the owner, the Draw Matrix or the Render Graph mirrors it (docs/site/direct-draw.md).

The model is a plane of 1 m that is seen only from above."""
from liberatools.engine_tests import Effect, LIMITED, Record, Scene, View, must

WITHOUT = {'unreal': 'an instance that is mirrored on its own is drawn inside out (#625)'}
PLANE = {name: 'plane' for name in ('/Engine/BasicShapes/Cube.Cube', '/Game/Tests/Transparent')}
SCENES = {f'{name}{", mirrored owner" if owner < 0 else ""}, {side}':
          Scene(Effect(f'spawnable/spawnable.{name}.lfxp', meshes=PLANE, scale=(owner, 1, 1)), view=View(4, (.5, y, -1.5), up=(0, 1, 0), sun=(0, -1, .1)), also=LIMITED).step(6, rendered=True).picture('end')
          for name in ('adapter', 'opaque-mirrored-local', 'model-mirrored-render') for owner in (1, -1) for side, y in (('above', 5), ('below', -5))}


def check(records: dict[str, Record]) -> None:
    lit = {name: sum(value > .02 for value in record.pictures['end'].bright()) for name, record in records.items()}
    wrong = {name: count for name, count in lit.items() if (count > 1000) != name.endswith('above') or name.endswith('below') and count}
    must(not wrong, f'a plane is seen from above and not from below, but these scenes have so many lit pixels: {wrong}')
