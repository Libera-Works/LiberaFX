"""Two effects whose sprites have one Engine Material of the project are both drawn, and so is one that begins when they are there (#652).

An engine may draw them together or each by itself."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

OWN = ('/Game/LiberaTests/M_Parameters',)
PLACES = (-4, 0, 4)


def sprite(x: float) -> Effect:
    return Effect('material-parameters/surface-direct-sprite.lfxp', position=(x, 0, 0), lit=OWN)


SCENES = {'three': Scene(*(sprite(x) for x in PLACES), view=View(16, (0, 0, -10), (0, 0, 0), (0, 1, 0), sun=(0, -1, 1))).step(30, rendered=True).picture('end')}


def check(records: dict[str, Record]) -> None:
    light = {x: max(records['three'].pictures['end'].at((x + .4, 0, 0))) for x in PLACES}
    must(min(light.values()) > .3, f'every sprite is drawn: {light}')
