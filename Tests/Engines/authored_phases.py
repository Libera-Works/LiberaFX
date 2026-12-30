"""An effect that tells its phases by its own time is one effect all along: Start, Loop and End (docs/design/scoped-lifecycle.md).

The model is red up to 1 s, green up to 4 s and blue from then on, each time at another place. Nothing ends the effect after its last phase."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

TIMES = {'start': (1, 'red'), 'start, late': (58, 'red'), 'loop': (63, 'green'), 'loop, late': (238, 'green'), 'end': (243, 'blue'), 'end, long after': (600, 'blue')}
scene, before = Scene('lifecycle/PhasePresetRender.lfxp', meshes={'/Engine/BasicShapes/Cube.Cube': 'cube'}, colored=('builtin:unlit-color',), view=View(6, (0, 0, -6), (0, 0, 0), (0, 1, 0)), also=LIMITED), 0
for name, (frame, _) in TIMES.items():
    scene.step(frame - before, rendered=True).picture(name).read(name)
    before = frame
SCENES = {'phases': scene}
PURE = {'red': (1, 0, 0), 'green': (0, 1, 0), 'blue': (0, 0, 1)}


def check(records: dict[str, Record]) -> None:
    record, places = records['phases'], []
    for name, (frame, color) in TIMES.items():
        picture = record.pictures[name]
        lit = [(x, y) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .1]
        must(len(lit) > 100, f'{name}: the model is drawn in frame {frame}: {len(lit)} pixels')
        other = {picture.pixel(x, y) for x, y in lit if max(abs(a - b) for a, b in zip(picture.pixel(x, y), PURE[color])) > .1}
        must(not other, f'{name}: in frame {frame} it is {color}, not {sorted(other)[:3]}')
        must(record[name].playing, f'{name}: the effect still plays in frame {frame}')
        places.append(tuple(round(sum(one[axis] for one in lit) / len(lit)) for axis in (0, 1)))
    must(places[0] == places[1] and places[2] == places[3] and places[4] == places[5] and len(set(places)) == 3, f'every phase has its own place: {places}')
