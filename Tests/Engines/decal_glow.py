"""A decal whose Engine Material has a light of its own glows twice as bright with a Color of 2 as with 1 (#647, docs/site/decal-renderer.md)."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity': 'no decal shader of Unity takes the colour of an effect by itself: a project gives its own one the property _LiberaDecalColor (docs/site/engine-differences.md)'}
SCENES = {name: Scene(f'visual-check/decal-glow-{name}.lfxp', glowing=('/Game/LiberaTests/DecalGlow.DecalGlow',), view=View(4, ground=True)).step(30, rendered=True).picture('end')
          for name in ('cpu-1', 'cpu-2', 'gpu-1', 'gpu-2')}


def check(records: dict[str, Record]) -> None:
    for kind in ('cpu', 'gpu'):
        one, two = (((max(records[f'{kind}-{light}'].pictures['end'].at((0, 0, 0))) + .055) / 1.055) ** 2.4 for light in (1, 2))
        must(one > .05 and 1.8 < two / one < 2.2, f'{kind}: twice as bright in linear light: {one:.3f} and {two:.3f}')
