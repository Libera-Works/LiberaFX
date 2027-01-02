"""The sun lights a CPU and a Direct Draw metaball with a lit two-sided Engine Material on the side that it comes from (docs/design/metaball-renderer.md).

Normals that point inwards leave the surface black, or light the other side."""
from liberatools.engine_tests import Effect, Picture, Record, Scene, View, must

OWN = ('/Game/LiberaTests/M_Parameters',)
SIDES = {'left': 1, 'right': -1}   # where the sun is, and the way that its light goes
SCENES = {f'{renderer} {side}': Scene(Effect(f'material-parameters/surface-{renderer}-metaball.lfxp', lit=OWN),
                                      view=View(6, (0, 2, -10), (0, 2, 0), (0, 1, 0), sun=(way, 0, 1))).step(80, rendered=True).picture('end')
          for renderer in ('cpu', 'direct') for side, way in SIDES.items()}


def light(picture: Picture) -> tuple[float, float]:
    """The brightest value of the picture, and how far to the right the middle of its light is."""
    values = [(x, max(picture.pixel(x, y)) ** 2.2) for y in range(picture.size) for x in range(picture.size)]
    return max(value for _, value in values), sum(x * value for x, value in values) / max(sum(value for _, value in values), 1e-9)


def check(records: dict[str, Record]) -> None:
    seen = {name: light(record.pictures['end']) for name, record in records.items()}
    dark = {name: bright for name, (bright, _) in seen.items() if bright < .1}
    must(not dark, f'the sun lights the surface: the brightest value is {dark}')
    for renderer in ('cpu', 'direct'):
        left, right = seen[f'{renderer} left'][1], seen[f'{renderer} right'][1]
        must(left < right - 1, f'{renderer}: the light is where the sun is: its middle is at {left:.1f} with the sun on the left, {right:.1f} on the right')
