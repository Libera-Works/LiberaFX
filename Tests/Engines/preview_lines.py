"""The lines of the live preview are drawn for particles on the CPU and on the GPU, and only when they are switched on (#510, docs/design/preview-lines.md).

Tests/PreviewLineTests.cs: a particle stands at the origin with a Velocity of 20 m/s up, so its line is 2 m long. Around it is a box of 3 m, seen from the front.
In -forces gravity changes the Velocity of the same particle, which stays where it is: a line of 0.49 m down. The rope is the sample CpuConstraintRope."""
from liberatools.engine_tests import Record, Scene, View, must

FRONT = View(6, (0, 1, -10), (0, 1, 0), (0, 1, 0), size=900)
SCENES = {name: Scene(f'lines/{name}.lfxp', view=FRONT).step(10, rendered=True).picture('end') for name in ('cpu', 'gpu', 'cpu-off', 'gpu-off', 'cpu-forces', 'gpu-forces')}
ROPE = View(3, (-1, -.4, -10), (-1, -.4, 0), (0, 1, 0), size=900)
SCENES |= {name: Scene(f'lines/{name}.lfxp', view=ROPE).step(90, rendered=True).picture('end') for side in ('cpu', 'gpu') for name in (f'{side}-rope', f'{side}-links', f'{side}-order')}


def count(picture, color) -> int:
    texels = picture.texels
    return sum(color(texels[first] / 255, texels[first + 1] / 255, texels[first + 2] / 255) for first in range(0, len(texels), 3))


def is_green(red, green, blue): return green > .5 and green > red + .2 and green > blue + .2
def is_red(red, green, blue): return red > .5 and red > green + .3 and red > blue + .3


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
        forces = records[f'{side}-forces'].pictures['end']
        r, g, b = forces.at((0, -.25, 0))
        must(r > .5 and b > .4 and g < r - .2, f'{side}: no line of force under the particle: {r:.2f} {g:.2f} {b:.2f}')
        for place in ((0, .2, 0), (0, -.7, 0)):
            must(max(forces.at(place)) < .1, f'{side}: the line of force is where it must not be, at {place}')
        rope, links, order = (records[f'{side}-{name}'].pictures['end'] for name in ('rope', 'links', 'order'))
        must(count(links, is_green) > count(rope, is_green) + 100, f'{side}: no green link along the rope')
        for name, color in (('green', is_green), ('red', is_red)):
            must(count(order, color) > count(rope, color) + 50, f'{side}: the order of the points has no {name} end')
