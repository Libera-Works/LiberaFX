"""The Scene Depth is the one of the camera that the game shows now, also after it has changed the camera (#566, #647, docs/design/world-layers.md).

16 particles fly from z = 2 along -z to a box that ends at z = 0. First a camera looks away from it, into nothing; then the game goes on with another one,
which looks at the box. In what the first one saw last there is nothing to fall onto.
The test ends after 64 steps, between two hits. They hit the box in step 38 and keep half their speed. Without rounding they are then back at exactly the height
of a hit 37 steps later, wherever the box is, so the last bit of the depth would decide whether an engine counts a hit there: no test may ask that."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unreal': 'the depth is that of what a player sees, and the cameras of a test are scene captures, which do not count'}
THERE, AWAY = View(8, (0, 0, 10), (0, 0, 0), (0, 1, 0), fov=40), View(8, (0, 0, 10), (0, 0, 20), (0, 1, 0), fov=40)


def scene(view: View) -> Scene:
    return Scene('sd/gpu-scene-depth.lfxp', manual_root=True, gpu={'particles': 0}, names='sd/gpu-scene-depth.node.txt', view=view).box((0, 0, -.5), (4, 4, 1)).step(4, rendered=True)


# The picture of an earlier scene may still be there, so the change comes first.
SCENES = {'another camera': scene(AWAY).other_camera(THERE).step(60, rendered=True).read('end'), 'one camera': scene(THERE).step(60, rendered=True).read('end')}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        heights = [round(particle.position[2], 2) for particle in record['end'].gpu['particles'].values()]
        must(len(heights) == 16 and all(-.1 < height < 1 for height in heights), f'{name}: the particles jump off the box, and are not at {heights}')
