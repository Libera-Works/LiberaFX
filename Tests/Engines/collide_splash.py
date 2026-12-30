"""A GPU particle that hits the ground tells it, and a splash is born there (#175, docs/design/event-points.md).

Drops fall 3 m onto a square of 4 m; Collide fires Emit Event and ends the drop. The points are where the drops were at the start of the
step in which they land. Of every frame the published words are compared with those of Core (Published)."""
from liberatools.engine_tests import Record, Scene, must

FRAMES = 150
APART = None   # when the points come back is up to the engine
scene = Scene('point-set/gpu-collide-splash.lfxp', manual_root=True, names='point-set/gpu-collide-splash.nodes.txt', cpu=('Splash',), gpu={'Drops': 0}, published=('Drops',))
for frame in range(FRAMES):
    scene.step(rendered=True).read(str(frame), only_ids=True)
SCENES = {'rain': scene}


def check(records: dict[str, Record]) -> None:
    hits = splashes = 0
    for frame in range(FRAMES):
        read = records['rain'][str(frame)]
        must(len(read.published['Drops']) == 1 and read.published['Drops'][0].events == 2, 'the Drops publish their Emit Events')
        for (x, y, z), *_ in read.published['Drops'][0].points:
            must(0 <= y <= .15 and abs(x) <= 2 and abs(z) <= 2, f'frame {frame}: a drop hits the ground at {(x, y, z)}')
            hits += 1
        splashes = max(splashes, len(read.cpu['Splash']))
    must(hits > 0, 'no drop hits the ground')
    must(read.published['Drops'][0].handed_over > 0 and splashes > 0, f'the hits come back {read.published["Drops"][0].handed_over} times, {splashes} splashes')
