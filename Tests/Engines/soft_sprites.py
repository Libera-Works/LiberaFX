"""A soft sprite fades where it meets the ground, and one with a camera fade by its distance to the camera (#175, #219, docs/design/soft-particles.md).

Of two sprites with a Procedural Material that cut the ground, one is soft. In front of the origin one that fades near the camera stands beside one
without a material. The cameras have no perspective. In the water of a Fluid 3D a sprite fades by the water before it (#470)."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

FILE = 'visual-check/visual-check.lfxp'
SCENES = {'material': Scene(FILE, view=View(8, (0, 1.2, 2), (0, .4, -6), (0, 1, 0), ground=True), also=LIMITED).step(30, rendered=True).picture('end'),
          'camera': Scene(FILE, view=View(12, (0, 1.2, -2), (0, .4, 6), (0, 1, 0), ground=True), also=LIMITED).step(30, rendered=True).picture('end'),
          'water': Scene(FILE, view=View(2.4, (-40, .25, -3), (-40, .25, 0), (0, 1, 0), size=480)).step(30, rendered=True).picture('end')}


def check(records: dict[str, Record]) -> None:
    picture = records['material'].pictures['end']
    (low_soft, low_hard), (high_soft, high_hard) = ([max(picture.at((x, y, -6))) ** 2.2 for x in (-1.5, 1.5)] for y in (.03, .6))
    must(min(low_hard, high_hard) > .02, f'the hard sprite is drawn: {low_hard:.2f} at the ground, {high_hard:.2f} above it')
    must(low_soft < .8 * low_hard, f'the soft sprite fades at the ground: {low_soft:.2f}, and the hard one {low_hard:.2f}')
    must(high_soft > .85 * high_hard, f'0.6 m above the ground both are the same: {high_soft:.2f} and {high_hard:.2f}')
    plain, far = (max(records['camera'].pictures['end'].at((x, .6, 6))) ** 2.2 for x in (1.5, 4.5))
    must(plain > .02, f'the sprite without a material is drawn: {plain:.2f}')
    must(.1 * plain < far < .85 * plain, f'the sprite that fades by its distance to the camera is fainter: {far:.2f}, and the one without a fade {plain:.2f}')
    if 'water' not in records:
        return
    light = {name: max(records['water'].pictures['end'].at(place)) ** 2.2 for name, place in
             (('water', (-40.125, .25, 0)), ('before', (-40.25, .25, -.1)), ('inside', (-40, .25, .15)), ('behind', (-39.75, .25, 1.2)))}
    parts = {name: (light[name] - light['water']) / (1 - light['water']) for name in ('before', 'inside', 'behind')}
    must(light['water'] > .02, f'the water is drawn: {light}')
    must(parts['before'] > .9 and .2 < parts['inside'] < .55 and parts['behind'] < .05, f'a sprite before the water, 15 cm deep in it, and behind it: this much is left of them {parts}')
