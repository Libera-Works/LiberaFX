"""Every kind of Fluid 2D is drawn, moves by itself and by its forces, starts empty again, and stands at its Draw Matrix (docs/site/fluid.md).

A picture is told by how many pixels are lit and where their middle is. The numbers are the same in every engine, because the solver is; when it is changed on purpose, they are taken again."""
from liberatools.engine_tests import Picture, Record, Scene, View, must

UP = (0, 1, 0)
# after 30 and after 90 frames: pixels, and their middle from the left and from the top of 200
SMALL = {'fluid-only': ((1282, 99, 156), (4252, 99, 135)), 'mixed': ((1282, 99, 156), (4252, 99, 135)), 'owner-matrix': ((1282, 99, 156), (4252, 99, 135)),
         'draw-matrix': ((1289, 141, 157), (4257, 141, 135)), 'generated-output': ((1286, 99, 156), (4252, 99, 135)), 'combustion': ((950, 99, 159), (3058, 99, 140)),
         'free-surface': ((9794, 99, 153), (9794, 99, 153)), 'vorticity': ((1218, 99, 158), (3872, 99, 141)), 'odd-grid': ((1404, 99, 155), (5384, 99, 124)), 'force-noise': ((2004, 106, 150), (12819, 111, 99)),
         'force-acceleration': ((1804, 109, 156), (5302, 126, 137)), 'force-curl': ((3180, 66, 163), (7137, 112, 112)), 'force-masked': ((1089, 98, 162), (3714, 116, 147)),
         'force-masked-empty': ((0, 0, 0), (0, 0, 0)), 'cold-fuel': ((0, 0, 0), (0, 0, 0)), 'combustion-oracle': ((894, 99, 163), (1116, 99, 162)), 'nested': ((1282, 99, 156), (4252, 99, 135)),
         'free-surface-source': ((9854, 99, 152), (10086, 99, 152)), 'shallow-water-source': ((662, 99, 97), (508, 99, 98)), 'generated-ribbon': ((1282, 99, 156), (4252, 99, 135))}
SAMPLES = {'FluidSmoke': ((79, 99, 126), (175, 101, 123)), 'FluidFire': ((126, 99, 124), (344, 100, 115)), 'FluidShallowWater': ((14600, 99, 99), (12138, 99, 100))}
TOLERANT = {'force-curl': .12}   # a fluid that whirls more is less alike where the colours are coarser, in Godot's Mobile
WANTED = SMALL | SAMPLES
SCENES = {name: Scene(f'f2d/{name}.lfxp' if name in SMALL else f'samples/{name}.lfxp', view=View(120, (0, 0, -200), (0, 0, 0), UP, size=200) if name in SMALL else View(6, (0, 2, -10), (0, 0, 0), UP, size=200))
          .step(30 if name in SMALL else 60, rendered=True).picture('early').step(60 if name in SMALL else 90, rendered=True).picture('late') for name in WANTED}
SCENES['fluid-only'].stop().step(4, rendered=True).picture('stopped').play().step(30, rendered=True).picture('again')


def seen(picture: Picture) -> tuple[int, int, int]:
    lit = [(at % picture.size, at // picture.size) for at, value in enumerate(picture.bright()) if value > .051]
    return len(lit), *(sum(place[axis] for place in lit) // max(1, len(lit)) for axis in (0, 1))


def same(a: tuple, b: tuple, part: float = .06) -> bool:
    return abs(a[0] - b[0]) <= max(12, part * b[0]) and max(abs(a[1] - b[1]), abs(a[2] - b[2])) <= 50 * part


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, (early, late) in WANTED.items():
        for when, wanted in (('early', early), ('late', late)):
            found = seen(records[name].pictures[when])
            if name == 'generated-ribbon' and not records[name].column.startswith('unity'):
                wanted = wanted[0], wanted[1], 198 - wanted[2]   # the picture on a ribbon is upside down there: issue 626
            if not same(found, wanted, TOLERANT.get(name, .06)):
                wrong.append(f'{name}, {when}: (pixels, their middle) {found}, not {wanted}')
    stopped, again = (seen(records['fluid-only'].pictures[when]) for when in ('stopped', 'again'))
    if stopped[0] or not same(again, WANTED['fluid-only'][0]):
        wrong.append(f'after Stop {stopped[0]} pixels are left, and a second play has {again}, not {WANTED["fluid-only"][0]}')
    must(not wrong, '; '.join(wrong))
