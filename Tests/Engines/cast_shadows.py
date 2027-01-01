"""Cast Shadows on the card of a Model Renderer or a Metaball Renderer: off it throws none, whatever the material; on an opaque or a masked one does (#647,
docs/site/procedural-resources.md#blending).

The camera looks straight down on a white floor under a slanting sun. What is dark on the floor is a shadow."""
from liberatools.engine_tests import Effect, Record, Scene, View, must

CUBE = {'/Engine/BasicShapes/Cube.Cube': 'cube'}
OWN = ('/Game/LiberaTests/M_Parameters',)
GROUPS = {'models': (('cpu-model', 'gpu-model', 'direct-model'), 8, 1), 'metaballs': (('cpu-metaball', 'gpu-metaball', 'direct-metaball'), 1.5, .6)}   # how far apart and how high


def scene(group: str, name: str) -> Scene:
    renderers, apart, high = GROUPS[group]
    return Scene(*(Effect(f'material-parameters/{name.format(renderer)}.lfxp', position=(apart * (index - 1.2), high, 0), meshes=CUBE,
                          **{'colored' if renderer.startswith('gpu') else 'lit': OWN}) for index, renderer in enumerate(renderers)),
                 view=View(3.2 * apart, size=480, white=True, sun=(1, -1.5, 0), shadows=True)).step(90, rendered=True).picture('end')


SCENES = {f'{name}, {group}': scene(group, file) for group in GROUPS for name, file in (('on opaque', 'shadow-{}-opaque'), ('on masked', 'shadow-{}-masked'),
          ('on alpha', 'shadow-{}-alpha'), ('off opaque', 'surface-{}-opaque'), ('off engine', 'surface-{}'))}


def dark(record: Record, x: float, apart: float) -> float:
    """How much of the floor behind the effect, seen from the sun, is in shadow, in parts of 1000."""
    picture = record.pictures['end']
    return sum(max(picture.at((x + apart * (.08 + a / 150), 0, apart * (b / 100 - .5)))) < .6 for a in range(100) for b in range(100)) / 10


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        renderers, apart, _ = GROUPS[name.split(', ')[1]]
        throws = name.startswith(('on opaque', 'on masked'))
        for index, renderer in enumerate(renderers):
            area = dark(record, apart * (index - 1.2), apart)
            if (area > 3) != throws:
                wrong.append(f'{name}: {renderer} has {area:.1f} thousandths of shadow')
    must(not wrong, '; '.join(wrong))
