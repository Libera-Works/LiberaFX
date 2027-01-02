"""The lines of the live preview are drawn for particles on the CPU and on the GPU, and only when they are switched on (#510, docs/design/preview-lines.md).

Tests/PreviewLineTests.cs: a particle stands at the origin with a Velocity of 20 m/s up, so its line is 2 m long. Around it is a box of 3 m, seen from the front."""
from liberatools.engine_tests import Record, Scene, View, must

FRONT = View(6, (0, 1, -10), (0, 1, 0), (0, 1, 0), size=900)
SCENES = {name: Scene(f'lines/{name}.lfxp', view=FRONT).step(10, rendered=True).picture('end') for name in ('cpu', 'gpu', 'cpu-off', 'gpu-off')}


def check(records: dict[str, Record]) -> None:
    for side in ('cpu', 'gpu'):
        picture = records[side].pictures['end']
        for height in (.2, 1, 1.8):
            red, green, blue = picture.at((0, height, 0))
            must(blue > .5 and green > .4 and red < blue - .2, f'{side}: no line of speed {height} m above the particle: {red:.2f} {green:.2f} {blue:.2f}')
        for place in ((0, -.25, 0), (0, 2.25, 0), (.3, 1, 0)):
            must(max(picture.at(place)) < .1, f'{side}: the line of speed is where it must not be, at {place}')
        for name, edge in {'left': (-1.5, 1.2), 'right': (1.5, 1.2), 'lower': (.7, -.5), 'upper': (.7, 2.5)}.items():
            near = [picture.at((edge[0] + x * .01, edge[1] + y * .01, 0)) for x in range(-2, 3) for y in range(-2, 3)]
            red, green, blue = max(near)
            must(red > .5 and blue < red - .2, f'{side}: the {name} edge of the box has no outline: {red:.2f} {green:.2f} {blue:.2f}')
        lit = sum(value > .05 for value in records[f'{side}-off'].pictures['end'].bright())
        must(lit == 0, f'{side}: switched off, {lit} pixels are drawn')
