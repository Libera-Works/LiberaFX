"""Procedural Models, Materials and Textures draw the same as Core computes them: samples, the numbers of tiles, and normals (docs/site/procedural-resources.md).

Eleven samples draw, change and are gone after Stop. Some materials and textures compare their own numbers with those of Core and are green where they
are the same, else red (#348, #405). A ball is red where Fresnel is above 0.4 (#410); balls with 5 and 12 textures are green when each is the right one
(#356). A ball is red, green and blue where the X, Y and Z of its normal are above 0.3, in the axes of the world or of the camera (#490); the Bent ones
have a picture in the Normal slot that leans by (0.6, 0.3) along U and V, or the direction (y, z, x). A model on the points of a spline draws nothing
until the owner has one, and says so once. Two models of Sweeps and a plate from two
lines cover each vertex that Core gives; one Sweep follows a spline that moves while it plays (#192), and one sees through the hole of the plate (#651).
An effect with a texture that moves plays where there is no compute, too: its material reads nothing in the place of the picture, so an additive draw
shows nothing, and the log names the card once, however often it plays (#645)."""
import math

from liberatools.engine_tests import LIMITED, Effect, Picture, Record, Scene, View, must

MOVING = ('Slash', 'Shockwave', 'Beam', 'FixedModel', 'ConnectedModel', 'PointModels', 'Tornado', 'EnergyBall')   # their textures need compute, so there is no picture of theirs to compare without it
SAMPLES = (*MOVING, 'Petals', 'PointSetPetals', 'Vine')
NUMBERS = ('LineDistances', 'TileCellsHexagons', 'TileCellsBricks', 'TileCellsTriangles', 'TileCellsRhombuses', 'TileCellsSphere', 'PictureMathsNumbers')
BALLS = ('FresnelBall', 'TexturesBall5', 'TexturesBall12')
NORMALS = ('SurfaceNormalBall', 'SurfaceNormalBallCamera', 'BentNormalBall', 'BentNormalBallWorld')
RED = {'flat': .36, 'near': .503, 'inside': 0}   # which part of the ball of Fresnel is
ALONG = 'SplinePetals', 'GpuSplinePetals'
KNOTS = (((-1.5, .5, -.5), (-.25, 0, 0), (.25, 0, .5)), ((-.5, .5, .75), (-.5, 0, 0), (.5, 0, 0)),
         ((.5, .5, -.25), (-.25, 0, .5), (.25, 0, -.5)), ((1.5, .5, .5), (-.25, 0, -.5), (.25, 0, 0)))   # as in ProceduralResourceTests.BeamKnots
AXIS, TURN, UP = (1, 2, 3), 40, (0, 1, 0)
ASLANT = (1.6, 1.2, 1.8)
LOOKS = {'front': (View(1, (0, 0, -3), up=UP, fov=60, size=200), 0, 1), 'aslant': (View(1, ASLANT, up=UP, fov=60, size=200), 0, 1), 'turned': (View(1, ASLANT, up=UP, fov=60, size=200), TURN, 1),
         'mirrored': (View(1, ASLANT, up=UP, fov=60, size=200), TURN, -1), 'flat': (View(2.4, ASLANT, up=UP, size=200), TURN, 1),
         'inside': (View(1, (0, 0, -.001), up=UP, fov=100, size=200), TURN, 1)}
SCENES = {name: Scene(f'procedural/{name}.lfxp', view=View(5, (4, 3, -6), (0, .8, 0), UP, size=240), also=() if name in MOVING else LIMITED)
          .step(6, rendered=True).picture('first').step(30, rendered=True).picture('later').stop().step(4, rendered=True).picture('stopped') for name in SAMPLES}
SCENES |= {name: Scene(f'procedural/{name}.lfxp', view=View(5, (4, 3, -6), (0, .8, 0), UP, size=240)).step(6, rendered=True).picture('end') for name in NUMBERS}
SCENES |= {name: Scene(f'procedural/{name}.lfxp', view=View(2.4, (0, 0, -5), up=UP, size=200), also=LIMITED).step(6, rendered=True).picture('flat')
           .look(View(1, (0, 0, -1.5), up=UP, fov=100, size=200)).step(2, rendered=True).picture('near')
           .look(View(1, (0, 0, -.001), up=UP, fov=100, size=200)).step(2, rendered=True).picture('inside') for name in BALLS}
SCENES |= {f'{name} {look}': Scene(Effect(f'procedural/{name}.lfxp', turn=turn, about=AXIS, scale=(mirror, 1, 1)), view=view, also=LIMITED).step(6, rendered=True).picture('end')
           for name in NORMALS for look, (view, turn, mirror) in LOOKS.items()}

SCENES |= {name: Scene(f'procedural/{name}.lfxp', view=View(5, (4, 3, -6), (0, .8, 0), UP, size=240), also=LIMITED if name == 'SplinePetals' else ())
           .step(5, seconds=.02, rendered=True).picture('waiting').spline(tuple((place, (0, 0, 0)) for place in ((-1, 0, 0), (0, 0, 1), (1, 0, 0))), closed=False)
           .step(5, seconds=.02, rendered=True).picture('there') for name in ALONG}
SCENES |= {name: Scene(f'procedural/{name}.lfxp', view=View(6, (4, 3, -6), (0, .8, 0), UP, size=300), also=LIMITED if name == 'SplineBeam' else ())
           .fact('vertices', f'procedural/{name}.vertices.txt') for name in ('SweepShapes', 'FilledPlate', 'FilledWord', 'SplineBeam')}
for name in ('SweepShapes', 'FilledPlate', 'FilledWord'):
    SCENES[name].step(1, seconds=.02, rendered=True).picture('end')
SCENES['SplineBeam'].spline(tuple(((x, y + .5, 0), before, after) for (x, y, _), before, after in KNOTS), closed=False).step(5, seconds=.02, rendered=True)
SCENES['SplineBeam'].spline(KNOTS, closed=False).step(5, seconds=.02, rendered=True).picture('end')

SCENES['texture that moves'] = (Scene(Effect('procedural/Slash.lfxp', plays=False), view=View(5, (4, 3, -6), (0, .8, 0), UP, size=240), also=LIMITED)
                                .play(answer='play').step(6, rendered=True).picture('end').stop().step(2).play(answer='again').step(2))


def dot(a, b) -> float:
    return sum(x * y for x, y in zip(a, b))


def turned(place, degrees: float) -> list[float]:
    """Around AXIS."""
    axis = [value / math.hypot(*AXIS) for value in AXIS]
    cos, sin = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
    across = [axis[1] * place[2] - axis[2] * place[1], axis[2] * place[0] - axis[0] * place[2], axis[0] * place[1] - axis[1] * place[0]]
    return [p * cos + c * sin + a * dot(axis, place) * (1 - cos) for p, c, a in zip(place, across, axis)]


def bent(name: str, own: list, place: list, turn: float, mirror: int, along: list) -> list | None:
    """The normal that the Normal slot makes of the ball's own; one that would point away from the camera stops at the rim."""
    lean = [own[1], own[2], own[0]]
    if name == 'BentNormalBall':
        # the ways of U and V on the ball that Core makes, at this place in the owner's own axes
        u, v = [-place[2], 0, place[0]], [0 - place[0] * place[1], 1 - place[1] ** 2, 0 - place[2] * place[1]]
        u, v = (turned([mirror * way[0] / math.hypot(*way), way[1] / math.hypot(*way), way[2] / math.hypot(*way)], turn) for way in (u, v))
        lean = [n * .7416 + a * .6 + b * .3 for n, a, b in zip(own, u, v)]
    away = dot(lean, along)
    if away > 0:
        lean = [n - a * away for n, a in zip(lean, along)]
    length = math.hypot(*lean)
    return None if length < .15 else [value / length for value in lean]


def normals(name: str, look: str, picture: Picture) -> tuple[int, int]:
    """How many pixels have the colour of the normal where their ray meets the ball, and how many another one."""
    _, turn, mirror = LOOKS[look]
    right = wrong = 0
    for y in range(0, picture.size, 2):
        for x in range(0, picture.size, 2):
            start, along = picture.ray(x + .5, y + .5)
            middle, inside = dot(start, along), math.hypot(*start) < .5
            root = middle ** 2 - dot(start, start) + 1
            if root < .05:   # beside the ball, or at its rim
                continue
            far = -middle + (1 if inside else -1) * math.sqrt(root)
            normal = [a + far * b for a, b in zip(start, along)]
            place = turned(normal, -turn)
            place[0] *= mirror
            normal = [-value for value in normal] if inside else normal
            if name.startswith('Bent'):
                if abs(place[1]) > .9:   # U has no way at the poles
                    continue
                normal = bent(name, normal, place, turn, mirror, along)
                if not normal:
                    continue
            wanted = [dot(normal, picture.right), dot(normal, picture.up), -dot(normal, picture.ahead)] if name.endswith('Camera') else normal
            if any(abs(value - .3) < .04 for value in wanted):
                continue
            same = all((seen > .5) == (value > .3) for seen, value in zip(picture.pixel(x, y), wanted))
            right, wrong = right + same, wrong + (not same)
    return right, wrong


def covered(picture: Picture, vertices: str) -> str:
    """What is wrong when the pixels that are drawn do not reach as far as these vertices, or leave one of them out."""
    lit = {(x, y) for y in range(picture.size) for x in range(picture.size) if max(picture.pixel(x, y)) > .02}
    places = [picture.where(tuple(float(value) for value in line.split())) for line in vertices.splitlines() if line.strip()]
    out = sum(not any((int(x) + right, int(y) + down) in lit for right in range(-2, 3) for down in range(-2, 3)) for x, y in places)
    ends = [[f(place[axis] for place in where) for f in (min, max) for axis in (0, 1)] for where in (lit or {(0, 0)}, places)]
    far = max(abs(a - b) for a, b in zip(*ends))
    return '' if not out and far < 2.5 else f'{out} of {len(places)} vertices are not drawn, and the picture ends {far:.1f} pixels from the last one'


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        pictures = record.pictures
        if name == 'texture that moves':
            if record.answers['play'] or record.answers['again']:
                wrong.append(f'{name}: Play answers {record.answers}')
            lit, told = sum(value > .02 for value in pictures['end'].bright()), [text for text in record.told if 'is left out' in text]
            if (lit > 20) != record.gpu_parts or not record.gpu_parts and lit:
                wrong.append(f'{name}: {lit} pixels are drawn')
            # Once in a process, so another test of the same editor may have had the line.
            if len(told) > (0 if record.gpu_parts else 1) or any("the Procedural Texture 'Slash Procedural Texture' is left out" not in text for text in told):
                wrong.append(f'{name}: the log says {told}')
            continue
        if name in SAMPLES:
            lit = {when: sum(value > .02 for value in picture.bright()) for when, picture in pictures.items()}
            if lit['first'] <= 20 or lit['stopped'] or pictures['first'].texels == pictures['later'].texels:
                wrong.append(f'{name}: pixels {lit}, and it {"stands still" if pictures["first"].texels == pictures["later"].texels else "moves"}')
        elif name in ALONG:
            waiting, there = (sum(value > .02 for value in pictures[when].bright()) for when in ('waiting', 'there'))
            told = sum("draws nothing until the Point Set 'Places' has points." in text for text in record.told)
            if waiting or there <= 20 or told != 1:
                wrong.append(f'{name}: {waiting} pixels without the spline and {there} with it, and the log says {told} times why')
        elif 'vertices' in record.facts:
            if text := covered(pictures['end'], record.facts['vertices']):
                wrong.append(f'{name}: {text}')
            if name == 'FilledPlate':   # its ring is 0.7 to 1.5 metres wide, 0.15 to both sides of z = 0
                hole, *ring = (max(pictures['end'].pixel(*(int(at) for at in pictures['end'].where(place)))) for place in ((0, .8, 0), (1.1, .8, -.15), (-1.1, .8, -.15), (0, 1.9, -.15)))
                if hole > .02 or min(ring) <= .02:
                    wrong.append(f'{name}: the hole has the brightness {hole:.2f} and the ring at least {min(ring):.2f}')
        elif name in NUMBERS or name in BALLS:
            for when, picture in pictures.items():
                colors = [picture.pixel(x, y) for y in range(picture.size) for x in range(picture.size)]
                red, green = sum(color[0] > .2 and color[0] > color[1] for color in colors), sum(color[1] > .2 and color[1] > color[0] for color in colors)
                wanted = RED[when] if name == 'FresnelBall' else 0
                if green + red < 700 or abs(red / (green + red) - wanted) > (.02 if name in BALLS else 0):
                    wrong.append(f'{name}, {when}: {red} pixels are red and {green} green, not {wanted:.0%}')
        else:
            right, other = normals(*name.split(), pictures['end'])
            if right < 1000 or other:
                wrong.append(f'{name}: {other} of {right + other} pixels have another direction')
    must(not wrong, f'{len(wrong)} wrong: ' + '; '.join(wrong[:14]))
