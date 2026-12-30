"""The sun of the scene lights the smoke of a Fluid 3D from its side, also when it turns while the effect stands still (#349, docs/design/fluid-3d-light.md).

The sample Fluid3DThickSmoke, seen from the front. The light turns in small steps without jumps in the picture, for the grid of the light is coarser than
the smoke, and without a sun the smoke is darker."""
from liberatools.engine_tests import Record, Scene, View, must

RIGHT, LEFT = (-1, -.45, 0), (1, -.45, 0)   # where the sun shines to: from the right, and from the left
TURNS = 8


def view(sun: tuple) -> View:
    return View(2, (.5, .9, -5), (.5, .7, .5), (0, 1, 0), size=200, sun=sun)


scene = Scene('samples/Fluid3DThickSmoke.lfxp', view=view(RIGHT)).step(50, rendered=True).picture('right').turn_sun(LEFT).step(1, seconds=0, rendered=True).picture('left')
for turn in range(TURNS):
    scene.turn_sun((-1, -.45, .3 + .018 * turn)).step(1, seconds=0, rendered=True).picture(f'turn {turn}')
SCENES = {'smoke': scene, 'no sun': Scene('samples/Fluid3DThickSmoke.lfxp', view=view(())).step(50, rendered=True).picture('dark')}


def check(records: dict[str, Record]) -> None:
    pictures = records['smoke'].pictures

    def halves(picture) -> tuple[float, float]:
        light = [value ** 2.2 for value in picture.bright()]
        size = picture.size
        return tuple(sum(light[y * size + x] for y in range(size) for x in range(size // 2 * side, size // 2 * (side + 1))) for side in (0, 1))
    right, left, dark = (halves(picture) for picture in (pictures['right'], pictures['left'], records['no sun'].pictures['dark']))
    must(sum(right) > 50 and right[1] / right[0] > 1.3 * left[1] / left[0], f'the bright side follows the sun: left and right half are {right} with the sun on the right, {left} on the left')
    must(sum(dark) < .7 * sum(left), f'without a sun the smoke is darker: {dark}, with it {left}')
    turns = [pictures[f'turn {turn}'].bright() for turn in range(TURNS)]
    jump = max(abs(a - 2 * b + c) for before, now, after in zip(turns, turns[1:], turns[2:]) for a, b, c in zip(before, now, after))
    must(jump < .045, f'the smoke shimmers while the sun turns: {jump:.4f}')
