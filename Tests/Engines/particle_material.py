"""The Material pin of a Renderer reads the values of each particle, those of a name and those of its Render Graph, on the CPU and on the GPU (docs/site/material-parameters.md).

Two squares of 0.8 m stand 0.6 m beside the middle. A value of the particle makes the left one dark and the right one light, in one draw. GpuRendererLinked has one square, in the middle."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

CPU, GPU = ('TwoParticles', 'HighCustomSlot', 'RendererLinked'), ('DynamicCustom', 'GpuDynamic', 'GpuTyped', 'GpuRendererLinked')
SCENES = {name: Scene(f'pm/{name}.lfxp', view=View(4, (0, 0, -4), (0, 0, 0), (0, 1, 0), size=200), also=LIMITED if name in CPU else ()).step(6, rendered=True).picture('end')
          .stop().step(6, rendered=True).picture('stopped') for name in CPU + GPU}
DARK, LIGHT = 71, 198   # on the screen: a colour of .25 with an alpha of .25, and .75 with .75
ON_SCREEN = {DARK: 34, LIGHT: 168}   # Compatibility mixes the colours of the screen


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        picture = record.pictures['end']
        squares = {0: LIGHT} if name == 'GpuRendererLinked' else {-.6: DARK, .6: LIGHT}
        for x, wanted in squares.items():
            if record.column == 'godot.gl_compatibility':
                wanted = ON_SCREEN[wanted]
            seen = [round(value * 255) for value in picture.at((x, 0, 0))]
            if max(abs(value - wanted) for value in seen) > 4:
                wrong.append(f'{name}: the square at x = {x} is {seen}, not {wanted}')
        lit = sum(value > .05 for value in picture.bright())
        if abs(lit - 1600 * len(squares)) > 80:
            wrong.append(f'{name}: {lit} pixels are lit, not {1600 * len(squares)}')
        if max(record.pictures['stopped'].bright()) > .02:
            wrong.append(f'{name}: something is left after Stop')
    must(not wrong, '; '.join(wrong))
