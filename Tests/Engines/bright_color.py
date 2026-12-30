"""A Color above 1 is not cut before it is mixed: (4, 2, 1) with an alpha of 0.1 gives 0.4, 0.2 and 0.1 on black, on a sprite and on a ribbon without a material (#223)."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SCENES = {name: Scene(f'material-parameters/surface-direct-{name}-plainbright.lfxp', view=View(12, (0, 0, -20), (0, 0, 0), (0, 1, 0)), also=LIMITED).step(10, rendered=True).picture('end') for name in ('sprite', 'ribbon')}
# What the picture can hold while it is mixed. URP draws a camera with a texture of its own straight into that texture, which here has 8 bits.
CUT = {'godot.gl_compatibility': 1, 'godot.mobile': 2, 'unity.urp': 1}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        picture = record.pictures['end']
        brightest = max((picture.pixel(x, y) for y in range(picture.size) for x in range(picture.size)), key=sum)
        light = [.1 * min(value, CUT.get(record.column, 4)) for value in (4, 2, 1)]
        wanted = [.1] * 3 if record.column == 'godot.gl_compatibility' else [1.055 * value ** (1 / 2.4) - .055 for value in light]
        must(max(abs(a - b) for a, b in zip(brightest, wanted)) < .02, f'{name}: its brightest pixel is {[round(value, 3) for value in brightest]}, not {[round(value, 3) for value in wanted]}')
