"""Each renderer of a Direct Draw is as large as its Draw Matrix says, down to nothing, and the effect goes on (#368, docs/site/direct-draw.md).

In the first second the scale of a sprite, a model and a metaball falls to 0, and the height of three others: the sprite is a line then, the
model a flat square, and the metaball keeps its size (the longest axis). Two more sprites grow with Time in their Render Graph, one of them in
a group that starts at 2.2 s and has a time of its own. A sprite of 1 m stands around its Draw Matrix (1, 2, 3), and a ribbon of 1 m begins there.
The sprite reads no Owner Matrix: it stands there too when its owner is a thousand kilometres away."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SEEN = {'sprite': (-4, 0), '0.35 m beside the middle of the sprite': (-3.65, 0), 'flat sprite': (-4, 2), 'model': (-2, .2), 'metaball': (0, 0), 'flat model': (-2, 2),
        'flat metaball': (0, 2), 'growing sprite, 0.15 m beside its middle': (2.15, 1), 'growing sprite, 0.35 m beside its middle': (2.35, 1), 'late sprite': (2.05, 3),
        'late sprite, 0.35 m beside its middle': (2.35, 3)}
# The sun shines on the tops of the models. None: a metaball that is smaller than its Voxel Size may be there or not
# (or one so thin); a model without any height has no normals for the sun.
SHOWN = {2: (1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0), 15: (1, 0, 1, 1, None, 1, 1, 1, 0, 0, 0), 28: (None, 0, None, None, None, 1, 1, 1, None, 0, 0), 75: (0, 0, 0, 0, 0, None, 1, 1, 1, 1, 0)}
scene = Scene('direct-shrink.lfxp', meshes={'/Engine/BasicShapes/Cube.Cube': 'cube'}, view=View(10, (0, 11, -10), (0, 1, 0), (0, 1, 0), size=400)).step(1, seconds=0)
for last, frame in zip((0, *SHOWN), SHOWN):
    scene.step(frame - last, seconds=1 / 30, rendered=True).picture(str(frame))
SCENES = {'shrinking': scene,
          **{name: Scene('direct-sprite.lfxp', position=owner, view=View(3, (1, 2, -10), (1, 2, 3), (0, 1, 0)), also=LIMITED).step(6, rendered=True).picture('end').stop().step(4, rendered=True).picture('stopped')
             for name, owner in (('sprite', (0, 0, 0)), ('sprite of a far owner', (1e6, -2.5e5, 5e4)))},
          'ribbon': Scene('direct-ribbon.lfxp', view=View(3, (1.5, 12, 3), (1.5, 2, 3), (0, 0, 1)), also=LIMITED).step(6, rendered=True).picture('end').stop().step(4, rendered=True).picture('stopped')}


def check(records: dict[str, Record]) -> None:
    for name in ('sprite', 'sprite of a far owner', 'ribbon'):
        end = records[name].pictures['end']
        lit = [(x, y) for y in range(end.size) for x in range(end.size) if min(end.pixel(x, y)) > .9]
        must(lit, f'the {name} is drawn')
        sides = [f(place[axis] for place in lit) * end.view.metres / end.size - end.view.metres / 2 for axis in (0, 1) for f in (min, max)]
        must(all(abs(abs(side) - .5) < .03 for side in sides), f'the {name} is a white square of 1 m around the middle: {[round(side, 2) for side in sides]}')
        must(max(records[name].pictures['stopped'].bright()) == 0, f'the {name} is gone after Stop')
    if 'shrinking' not in records:
        return
    for frame, shown in SHOWN.items():
        for (name, (x, y)), wanted in zip(SEEN.items(), shown):
            color = records['shrinking'].pictures[str(frame)].at((x, y, 0))
            must(wanted is None or (max(color) > .1) == bool(wanted), f'at {frame / 30:.2f} s the {name} is {"missing" if wanted else "drawn"}: {color}')
