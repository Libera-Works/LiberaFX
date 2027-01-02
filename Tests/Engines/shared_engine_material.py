"""Two effects whose sprites have one Engine Material of the project are both drawn, and so is one that begins when they are there (#652).

An engine may draw them together or each by itself. In Unity a shader that does not read LIBERA FX's rows of a sprite is asked too, also the one for
Unity's own particles: each sprite is at its place, those of one effect too, and so are the sprites and the models of GPU particles."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

OWN = ('/Game/LiberaTests/M_Parameters',)
PLACES = (-4, 0, 4)
CUBE = {'/Engine/BasicShapes/Cube.Cube': 'cube'}


def scene(only: str = '', **material) -> Scene:
    effects = [Effect('material-parameters/surface-direct-sprite.lfxp', position=(x, 0, 0), **material) for x in PLACES]
    return Scene(*effects, view=VIEW, only=only).step(30, rendered=True).picture('end')


def rising(renderer: str = 'cpu-sprite', **material) -> Scene:
    """A particle begins in each second and rises 1 m in it."""
    return Scene(Effect(f'material-parameters/plain-{renderer}.lfxp', meshes=CUBE, **material), view=VIEW, only='unity').step(270, rendered=True).picture('end')


VIEW = View(16, (0, 0, -10), (0, 0, 0), (0, 1, 0), sun=(0, -1, 1))
SCENES = {'three': scene(lit=OWN), 'particles': scene('unity', particle=OWN), 'rising': rising(lit=OWN), 'particles rising': rising(particle=OWN),
          'GPU rising': rising('gpu-sprite', lit=OWN), 'GPU particles rising': rising('gpu-sprite', particle=OWN), 'GPU models rising': rising('gpu-model', lit=OWN)}


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        picture = record.pictures['end']
        if name.endswith('rising'):
            seen = [y / 10 for y in range(-10, 50) if max(picture.at((0, y / 10, 0))) > .3]
            must(seen and seen[-1] - seen[0] > 2, f'{name}: the sprites of one effect are where they belong: light at the heights {seen}')
            continue
        light = {x: max(picture.at((x + .4, 0, 0))) for x in PLACES}
        must(min(light.values()) > .3, f'{name}: every sprite is drawn: {light}')
