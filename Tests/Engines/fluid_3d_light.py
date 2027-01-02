"""The sun of the scene lights the smoke of a Fluid 3D from its side, also when it turns while the effect stands still, and so do Light Renderers
(#349, docs/design/fluid-3d-light.md).

The sample Fluid3DThickSmoke, seen from the front. The light turns in small steps without jumps in the picture, for the grid of the light is coarser than
the smoke, and without a sun the smoke is darker. Without a sun the lights of another effect, fake ones and engine lights of CPU and GPU particles,
make the side brighter that they stand on, and the smoke is dark again when that effect has stopped. They stand so far away that no part of the smoke
is as bright as a picture can show: there both sides would be alike."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

RIGHT, LEFT = (-1, -.45, 0), (1, -.45, 0)   # where the sun shines to: from the right, and from the left
TURNS = 8


def view(sun: tuple) -> View:
    return View(2, (.5, .9, -5), (.5, .7, .5), (0, 1, 0), size=200, sun=sun)


scene = Scene('samples/Fluid3DThickSmoke.lfxp', view=view(RIGHT)).step(50, rendered=True).picture('right').turn_sun(LEFT).step(1, seconds=0, rendered=True).picture('left')
for turn in range(TURNS):
    scene.turn_sun((-1, -.45, .3 + .018 * turn)).step(1, seconds=0, rendered=True).picture(f'turn {turn}')
SCENES = {'smoke': scene, 'no sun': Scene('samples/Fluid3DThickSmoke.lfxp', view=view(())).step(50, rendered=True).picture('dark').step(20, rendered=True).picture('later')}

# Five lights, 1 m apart along x, from 3 m left of the effect to 1 m right of it; of engine lights only the three at the left are on. The nearest stands
# 1.2 m left of the box, which is 1.25 m wide, or 1.2 m right of it.
LAMPS = {'lights': -.2, 'lights-fake': -2.2, 'lights-gpu': -.2, 'lights-gpu-fake': -2.2}
SCENES |= {f'{name} {side}': Scene(Effect('samples/Fluid3DThickSmoke.lfxp'), Effect(f'visual-check/{name}.lfxp', position=(x, .7, .6)), view=view(()))
           .step(50, rendered=True).picture('lit').stop(of=1).step(20, rendered=True).picture('stopped')
           for name, left in LAMPS.items() for side, x in (('left', left), ('right', 5.45))}


def check(records: dict[str, Record]) -> None:
    pictures = records['smoke'].pictures

    def halves(picture) -> tuple[float, float]:
        light = [value ** 2.2 for value in picture.bright()]
        size = picture.size
        return tuple(sum(light[y * size + x] for y in range(size) for x in range(size // 2 * side, size // 2 * (side + 1))) for side in (0, 1))
    right, left, dark = (halves(picture) for picture in (pictures['right'], pictures['left'], records['no sun'].pictures['dark']))
    must(sum(right) > 50 and right[1] / right[0] > 1.3 * left[1] / left[0], f'the bright side follows the sun: left and right half are {right} with the sun on the right, {left} on the left')
    must(sum(dark) < .7 * sum(left), f'without a sun the smoke is darker: {dark}, with it {left}')
    later = halves(records['no sun'].pictures['later'])
    for name in LAMPS:
        lit = {side: halves(records[f'{name} {side}'].pictures['lit']) for side in ('left', 'right')}
        for side in lit:
            must(sum(lit[side]) > 1.2 * sum(dark), f'{name} on the {side} light the smoke: {lit[side]}, without them {dark}')
            white = max(records[f'{name} {side}'].pictures['lit'].bright())
            must(white < .99, f'{name} on the {side} are too bright to compare the sides of the smoke: {white}')
            stopped = halves(records[f'{name} {side}'].pictures['stopped'])
            must(sum(stopped) < 1.1 * sum(later), f'{name} on the {side} have stopped and the smoke still has their light: {stopped}, without them {later}')
        must(lit['left'][0] * lit['right'][1] > 1.3 * lit['left'][1] * lit['right'][0], f'the bright side is the one where {name} stand: left and right half are {lit}')
    turns = [pictures[f'turn {turn}'].bright() for turn in range(TURNS)]
    jump = max(abs(a - 2 * b + c) for before, now, after in zip(turns, turns[1:], turns[2:]) for a, b, c in zip(before, now, after))
    must(jump < .045, f'the smoke shimmers while the sun turns: {jump:.4f}')
