"""A decal that is small on the screen is still drawn: only its Render Graph and its card say when it goes (#647, docs/site/decal-renderer.md).

2 m large and 60 m away it is 9 pixels wide."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
SCENES = {file[:3]: Scene(f'visual-check/decal-angle-{file}.lfxp', view=View(20, (0, 60, 0), ground=True, fov=60)).step(30, rendered=True).picture('end') for file in ('cpu', 'gpu-0')}


def check(records: dict[str, Record]) -> None:
    lit = {kind: sum(value > .5 for value in record.pictures['end'].bright()) for kind, record in records.items()}
    must(all(50 < count < 120 for count in lit.values()), f'about 85 pixels of each decal are lit: {lit}')
    light = {kind: max(record.pictures['end'].bright()) for kind, record in records.items()}
    must(min(light.values()) > .9, f'it is white, as from near, and not faded: {light}')
