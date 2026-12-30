"""Everything that depends on the camera is worked out for each camera that draws: two at once see each their own (#285, #300, #303, docs/design/camera-views.md).

Two cameras stand 3 m to the right and to the left of the effect. The colours are red for a camera on the right and green for one on the left; the
sizes are full for one on the right and nothing for the other. Then they change places. A decal is one object for all cameras of an engine, so it
follows one of them, and the log says so."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

RIGHT, LEFT = (View(5, (x, 0, -6), size=200, sun=(0, -.3, 1)) for x in (3, -3))
# In Godot's Compatibility renderer sprites and models follow one camera (docs/site/godot-compatibility.md)
EVERYWHERE = 'per-view-ribbon', 'per-view-chain-ribbon', 'per-view-metaball'
CPU_COLORS, GPU_COLORS = ('per-view', 'per-view-ribbon', 'per-view-chain-ribbon'), ('per-view-gpu', 'per-view-gpu-ribbon')
CPU_SIZES = 'per-view-model', 'per-view-metaball', 'per-view-wrap'
GPU_SIZES = 'per-view-gpu-model', 'per-view-wrap-gpu'
CUBE = {'/Engine/BasicShapes/Cube.Cube': 'cube'}
SCENES = {name: Scene(f'draw-order/{name}.lfxp', meshes=CUBE if name.endswith('model') else None, view=RIGHT, beside=LEFT, also=LIMITED if name in EVERYWHERE else ())
          .step(60, rendered=True).picture('first').look(LEFT).look(RIGHT, beside=True).step(6, rendered=True).picture('changed') for name in CPU_COLORS + GPU_COLORS + CPU_SIZES + GPU_SIZES}
SCENES['two effects'] = Scene(Effect('draw-order/per-view.lfxp', position=(0, .7, 0)), Effect('draw-order/per-view.lfxp', position=(0, -.7, 0)), view=RIGHT, beside=LEFT).step(10, rendered=True).picture('first')


def pixels(picture) -> dict[str, int]:
    """How many are red, green, or anything but black."""
    count = {'red': 0, 'green': 0, 'any': 0}
    for y in range(picture.size):
        for x in range(picture.size):
            red, green, blue = picture.pixel(x, y)
            if max(red, green, blue) > .2:
                count['any'] += 1
                count['red'] += red > 2 * green
                count['green'] += green > 2 * red
    return count


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        for when in record.pictures:
            on_right, on_left = (record.pictures, record.beside) if when == 'first' else (record.beside, record.pictures)
            right, left = pixels(on_right[when]), pixels(on_left[when])
            if name in CPU_SIZES + GPU_SIZES:
                right_one = right['any'] > 20 and left['any'] == 0
            else:
                right_one = right['red'] > 20 and right['green'] == 0 and left['green'] > 20 and left['red'] == 0
            if not right_one:
                wrong.append(f'{name}, {when}: the camera on the right sees {right}, the one on the left {left}')
    must(not wrong, '; '.join(wrong))
