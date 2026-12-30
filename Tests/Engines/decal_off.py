"""A decal that is off at a quality tier or a Feature Level is not drawn, also alone in its effect, on the CPU and on the GPU (#391).

decal-off-*-low is off on Low. A package has the Feature Levels of one engine; in decal-off-*-never-* every renderer of it has level 1, where the
decal is off on every tier."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only'}
TIERS = ('High', 2), ('Low', 0), ('High again', 2)
SCENES = {}
for kind in ('cpu', 'gpu'):
    scene = SCENES[kind] = Scene(f'draw-order/decal-off-{kind}-low.lfxp', view=View(6, ground=True))
    for name, tier in TIERS:
        scene.tier(tier).step(20, rendered=True).picture(name)
    for engine in ('godot', 'unity', 'unreal'):
        SCENES[f'{kind} never {engine}'] = Scene(f'draw-order/decal-off-{kind}-never-{engine}.lfxp', view=View(6, ground=True), only=engine).tier(2).step(20, rendered=True).picture('High')


def check(records: dict[str, Record]) -> None:
    for kind in ('cpu', 'gpu'):
        lit = {name: sum(value > .15 for value in picture.bright()) for name, picture in records[kind].pictures.items()}
        must(lit['High'] > 200 and lit['High again'] > 200 and lit['Low'] == 0, f'{kind}: pixels of the decal: {lit}')
        never = sum(value > .15 for value in records[f'{kind} never {records[kind].engine}'].pictures['High'].bright())
        must(never == 0, f'{kind}: the decal is off at the only Feature Level, but {never} pixels of it are drawn')
