"""Two cameras far from each other, as in a split screen, each have the effect that Camera Wrap puts around them (#647, docs/design/camera-views.md).

The wrap repeats every 20 m, so a camera 200 m further on sees a sprite at the same place in its picture."""
from liberatools.engine_tests import Record, Scene, View, must

NEAR, FAR = (View(5, (x + 3, 0, -6), (x, 0, 0), size=200) for x in (0, 200))
SCENES = {name: Scene(f'draw-order/{name}.lfxp', view=NEAR, beside=FAR).step(60, rendered=True).picture('end') for name in ('per-view-wrap', 'per-view-wrap-gpu')}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        near, far = (sum(value > .2 for value in picture.bright()) for picture in (record.pictures['end'], record.beside['end']))
        must(near > 20 and abs(near - far) < .1 * near, f'{name}: both cameras see as much: {near} pixels and, 200 m further on, {far}')
