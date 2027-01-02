"""More than 8 decals on one mesh: the renderers of Godot that leave the others out say so once, and name the mesh (#546, docs/site/decal-renderer.md).

An effect has two decals. Four of them fill the limit, a fifth one goes past it."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
SCENES = {name: Scene(*[Effect('draw-order/decal-stack-green.lfxp')] * count, view=View(4, ground=True), also=LIMITED).step(130, rendered=True).picture('end')
          for name, count in (('eight', 4), ('ten', 5))}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        told = sum('has more than 8 decals' in text for text in record.told)
        wanted = int(name == 'ten' and record.column in ('godot.mobile', 'godot.gl_compatibility'))
        must(told == wanted, f'{name}: the log says it {told} times, not {wanted}: {record.told}')
