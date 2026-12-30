"""A Procedural Material reads its particle and blends as it says, on every renderer (#337, #341, #342, #343, #548, docs/site/material-parameters.md).

What it reads: a particle a second, the first after one, rises at 1 m/s and lives 4 s; the material shows (its age, a random value, Custom 0), and the particle's colour
after the Render Graph. How it blends: green 0.5 with opacity 0.5, over black and before a wall of light (1, 0.36, 0.03): only the
material decides. An opacity over 1 or under 0 counts as it is, where the engine can do that (docs/site/procedural-resources.md#opacity-range)."""
from collections import Counter

from liberatools.engine_tests import LIMITED, Effect, Picture, Record, Scene, View, must

FRONT = {'eye': (0, 2, -10), 'at': (0, 2, 0), 'up': (0, 1, 0)}
SHAPES = ('sprite', 'model')
READS = [f'{what}-{side}-{shape}' for what in ('values', 'color') for side in ('cpu', 'gpu') for shape in (*SHAPES, 'trail')]
WALL = (1, .36, .03)
BLENDS = {'alpha': ((0, .25, 0), (.5, .43, .015)), 'additive': ((0, .25, 0), (1, .61, .03)), 'opaque': ((0, .5, 0),) * 2, 'masked': ((0, .5, 0),) * 2,
          'over': ((0, .75, 0), (0, .57, 0)), 'under': ((0, 0, 0), (1, .29, .045))}   # over black, before the wall
CUT = {'over': ((0, .5, 0),) * 2, 'under': ((0, 0, 0), WALL)}   # a picture with 8 bits takes 0 to 1
TRANSLUCENT = {'over': ((0, .75, 0),) * 2, 'under': ((0, 0, 0), WALL)}   # Unreal takes nothing away from what is behind
SCREEN = 'alpha', 'additive'   # Compatibility mixes these as sRGB values (docs/site/godot-compatibility.md#colours)
RENDERERS = [f'{side}-{shape}' for side in ('direct', 'cpu', 'gpu') for shape in (*SHAPES, 'metaball')] + ['direct-ribbon', 'gpu-ribbon']


def limited(name: str) -> tuple:
    return () if 'gpu' in name else LIMITED


SCENES = {name: Scene(f'material-parameters/{name}.lfxp', view=View(6, **FRONT), also=limited(name)).step(165, rendered=True).picture('end') for name in READS}
for renderer in RENDERERS:
    for index, blend in enumerate(BLENDS):
        for wall in (False, True):
            effects = [Effect(f'material-parameters/surface-{renderer}-{blend}.lfxp')]
            if wall:
                effects.append(Effect('material-parameters/light-direct-model.lfxp', position=(0, 2, 10), scale=(12, 12, 12)))
            SCENES[f'{renderer} {blend}{" wall" if wall else ""}'] = Scene(*effects, view=View(6, **FRONT, size=120), also=limited(renderer)).step(80, rendered=True).picture('end')


def screen(light: tuple) -> tuple:
    return tuple(value * 12.92 if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055 for value in light)


def shown(picture: Picture) -> list[tuple]:
    """The colours that cover something, the most frequent ones first."""
    return [color for color, count in Counter(tuple(round(value * 255) for value in picture.pixel(x, y)) for y in range(picture.size) for x in range(picture.size)).most_common(6) if count > 5]


def check(records: dict[str, Record]) -> None:
    wrong, column = [], next(iter(records.values())).column
    blends = BLENDS | (CUT if column in ('unity.urp', 'godot.mobile', 'godot.gl_compatibility') else TRANSLUCENT if column.startswith('unreal') else {})
    for name in READS:
        if name not in records:
            continue
        picture = records[name].pictures['end']
        for height in (.75, 1.75):
            at = height - .2 if name.endswith('trail') else height   # a trail is behind its particle
            color, wanted = picture.at((0, at, 0)), screen((at / 4, 0, .5)) if name.startswith('values') and not name.endswith('trail') else None
            if name.startswith('color'):
                must(min(color) > .98, f'{name}: the particle {height} m high is white after its Render Graph: {color}')
            elif wanted:
                must(abs(color[0] - wanted[0]) < .03 and abs(color[2] - wanted[2]) < .02, f'{name}: {height} m high the age and Custom 0 are {color[0]:.3f} and {color[2]:.3f}, not {wanted[0]:.3f} and {wanted[2]:.3f}')
            else:
                must(abs(color[0] - screen((at / 4, 0, 0))[0]) < .05, f'{name}: {at} m high the trail keeps the age {screen((at / 4, 0, 0))[0]:.3f}, not {color[0]:.3f}')
    for renderer in RENDERERS:
        for blend, colors in blends.items():
            for wall, light in zip(('', ' wall'), colors):
                if f'{renderer} {blend}{wall}' not in records:
                    continue
                wanted = screen(light)
                if column == 'godot.gl_compatibility' and blend in SCREEN:
                    behind = screen(WALL) if wall else (0, 0, 0)
                    wanted = tuple(min(1, new * .5 + old * (.5 if blend == 'alpha' else 1)) for new, old in zip(screen((0, .5, 0)), behind))
                wanted = tuple(round(value * 255) for value in wanted)
                seen = shown(records[f'{renderer} {blend}{wall}'].pictures['end'])
                if not any(max(abs(a - b) for a, b in zip(color, wanted)) <= 5 for color in seen):
                    wrong.append(f'{renderer}, {blend}{", before the wall" if wall else ""}: {wanted} is not among {seen}')
    must(not wrong, f'{len(wrong)} wrong: {wrong[:12]}')
