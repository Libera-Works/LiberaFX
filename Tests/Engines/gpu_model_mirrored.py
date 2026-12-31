"""A model of a GPU particle that its Render Graph mirrors shows its outside (#625, docs/site/render-graph.md).

The model is a plane of 1 m that is seen only from above. Unreal learns from the GPU that a model is mirrored, some frames after it drew it: the
earlier pictures are those frames."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

WITHOUT = {engine: 'the models of GPU particles are one instanced draw with one front side: a mirrored one is drawn inside out' for engine in ('unity', 'godot')}
SCENES = {}
for side, y in (('above', 20), ('below', -20)):
    SCENES[side] = Scene(Effect('gpu-model.mirrored.lfxp', meshes={'/Engine/BasicShapes/Cube.Cube': 'plane'}), view=View(6, (0, y, -20), (0, .5, 0), (0, 1, 0), size=240))
    SCENES[side].step(20, rendered=True)
    for early in range(6):
        SCENES[side].picture(f'early {early}').step(1, rendered=True)
    SCENES[side].picture('end')


def check(records: dict[str, Record]) -> None:
    above, below = (sum(value > .05 for value in records[side].pictures['end'].bright()) for side in ('above', 'below'))
    must(above > 100 and below == 0, f'mirrored planes are seen from above and not from below: {above} and {below} pixels')
