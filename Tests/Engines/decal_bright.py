"""A decal without a material is no brighter than white: a Color above 1 is 1 (#647, docs/site/decal-renderer.md).

Its Color is 2, and the sun gives the floor half its light, so the picture says whether it is 1 or 2."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
SCENES = {'bright': Scene('visual-check/decal-bright.lfxp', view=View(4, ground=True, sun=(3 ** .5, -1, 0))).step(30, rendered=True).picture('end')}


def check(records: dict[str, Record]) -> None:
    light = max(records['bright'].pictures['end'].at((0, 0, 0)))
    must(.6 < light < .85, f'a white floor in half the light is 0.74 bright in sRGB, and 1 with a decal of 2: {light:.3f}')
