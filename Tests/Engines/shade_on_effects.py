"""Light falls on a sprite and a ribbon with a lit Engine Material, and a model that stands before the sun shades them, as it shades a model (#647).

The ribbon goes from its place to the right."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

CUBE = {'/Engine/BasicShapes/Cube.Cube': 'cube'}
OWN = ('/Game/LiberaTests/M_Parameters',)
DRAWS = {'direct-sprite': -5, 'direct-ribbon': 0, 'direct-model': 5}
SHADE = Effect('material-parameters/shadow-direct-model-opaque.lfxp', position=(0, 4, -4), scale=(20, 1, 3), meshes=CUBE)


def scene(*shade: Effect) -> Scene:
    return Scene(*(Effect(f'material-parameters/surface-{name}.lfxp', position=(x, 0, 0), meshes=CUBE, lit=OWN) for name, x in DRAWS.items()), *shade,
                 view=View(16, (0, 0, -10), (0, 0, 0), (0, 1, 0), sun=(0, -1, 1), shadows=True)).step(30, rendered=True).picture('end')


SCENES = {'in the sun': scene(), 'in the shade': scene(SHADE)}


def check(records: dict[str, Record]) -> None:
    light = {name: {draw: max(record.pictures['end'].at((x + .4, 0, 0))) for draw, x in DRAWS.items()} for name, record in records.items()}
    must(min(light['in the sun'].values()) > .3 and max(light['in the shade'].values()) < .15, f'bright in the sun and dark in the shade: {light}')
