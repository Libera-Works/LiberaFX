"""Every kind of Fluid 3D is drawn and moves, with the particles that it carries (#119, #191, docs/site/fluid.md).

Smoke, fire, explosion, water and spray of the samples, and a smoke that a World Field of more than 4096 numbers draws to the right. How a picture is told: Tests/Engines/fluid_2d_drawn.py."""
from liberatools.engine_tests import Picture, Record, Scene, View, must

STEP = 1 / 30
# after 20 and after 60 frames of 1/30 s: pixels, and their middle from the left and from the top of 200
WANTED = {'Fluid3DSmoke': ((272, 95, 115), (628, 95, 103)), 'Fluid3DFire': ((128, 95, 121), (448, 95, 107)), 'Fluid3DExplosion': ((909, 102, 101), (1793, 102, 90)), 'Fluid3DWater': ((764, 95, 124), (764, 95, 124)),
          'Fluid3DParticles': ((272, 95, 115), (635, 95, 103)), 'Fluid3DWorldField': ((452, 100, 104), (649, 103, 104)), 'Fluid3DSpray': ((3136, 115, 113), (3311, 115, 112))}
SEEN = View(5, (.6, 2, -8), (.6, .8, .6), (0, 1, 0), size=200)
SCENES = {name: Scene(f'samples/{name}.lfxp', view=SEEN).step(20, seconds=STEP, rendered=True).picture('early').step(40, seconds=STEP, rendered=True).picture('late') for name in WANTED}
SCENES['many fields'] = Scene('wf/fluid-world-large.lfxp', view=SEEN).step(66, seconds=STEP, rendered=True).picture('late')


def seen(picture: Picture) -> tuple[int, int, int]:
    lit = [(at % picture.size, at // picture.size) for at, value in enumerate(picture.bright()) if value > .051]
    return len(lit), *(sum(place[axis] for place in lit) // max(1, len(lit)) for axis in (0, 1))


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, (early, late) in WANTED.items():
        for when, wanted in (('early', early), ('late', late)):
            found = seen(records[name].pictures[when])
            if abs(found[0] - wanted[0]) > max(12, .08 * wanted[0]) or max(abs(a - b) for a, b in zip(found[1:], wanted[1:])) > 2:
                wrong.append(f'{name}, {when}: (pixels, their middle) {found}, not {wanted}')
    drawn = seen(records['many fields'].pictures['late'])
    if drawn[0] < 100 or drawn[1] < 100:
        wrong.append(f'many fields: the smoke goes to the right: (pixels, their middle) {drawn}')
    must(not wrong, '; '.join(wrong))
