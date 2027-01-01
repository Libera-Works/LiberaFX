"""A Procedural Material receives the fog of the scene, as the engine's own materials do (#647, docs/site/procedural-resources.md#blending).

The fog is red and the pictures are green: what is left of the green is how much the fog lets through, and the red is the light of the fog. Everything
stands 12 m before the camera, beside a cube with an unlit material of the engine. Alpha goes towards the colour of the fog, an additive picture only
gets weaker, and an opaque one gets both as the cube does. With Receive Fog off a picture stays as it is; Unreal cannot do that for an opaque one."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

CUBE = {'/Engine/BasicShapes/Cube.Cube': 'cube'}
GROUPS = {'cpu': ('cpu-sprite', 'cpu-model', 'direct-sprite', 'direct-model', 'direct-ribbon'),
          'gpu': ('gpu-sprite', 'gpu-model', 'gpu-ribbon', 'cpu-metaball', 'gpu-metaball', 'direct-metaball')}
BLENDS = ('alpha', 'additive', 'opaque')
OFF = ('cpu-sprite', 'cpu-model', 'direct-ribbon', 'cpu-metaball', 'gpu-sprite', 'gpu-model', 'gpu-metaball')
PLACES = [(x, y) for y in (-1.5, 1.5) for x in (-4, -1.4, 1.4, 4)]


def scene(renderers: tuple, blend: str, fog: float, more: str = '', **engines: object) -> Scene:
    effects = [Effect('material-parameters/surface-cpu-model.lfxp', position=(0, 4.2, 0), meshes=CUBE, colored=('/Game/LiberaTests/M_Parameters',))]
    effects += [Effect(f'material-parameters/surface-{renderer}-{blend}{more}.lfxp', position=(x, y, 0)) for renderer, (x, y) in zip(renderers, PLACES)]
    return Scene(*effects, view=View(14, (0, 1, -12), (0, 1, 0), (0, 1, 0), size=560, fov=60, sun=(), fog=fog), **engines).step(90, rendered=True).picture('end')


SCENES = {f'{group} {blend} {name}': scene(GROUPS[group], blend, fog, also=LIMITED if group == 'cpu' else ()) for group in GROUPS for blend in BLENDS for name, fog in (('clear', 0), ('fog', .08))}

SCENES |= {f'off {blend} {name}': scene(OFF, blend, fog, '-nofog') for blend in BLENDS[:2] for name, fog in (('clear', 0), ('fog', .08))}
SCENES |= {f'off opaque {name} {engine}': scene(OFF, 'opaque', fog, '-nofog', only=engine) for engine in ('godot', 'unity') for name, fog in (('clear', 0), ('fog', .08))}


def greenest(record: Record, place: tuple) -> tuple[float, ...]:
    """The light of the pixel of this effect that is the most green; the particles rise from its place."""
    picture = record.pictures['end']
    return tuple(value ** 2.2 for value in max((picture.at((place[0] + x / 20, place[1] + y / 20, 0)) for x in range(-16, 21) for y in range(-10, 36)),
                                               key=lambda color: (color[1], -color[0])))


def check(records: dict[str, Record]) -> None:
    wrong = []
    for group, renderers in GROUPS.items():
        for blend in BLENDS:
            if f'{group} {blend} fog' not in records:
                continue
            clear, fog = (records[f'{group} {blend} {name}'] for name in ('clear', 'fog'))
            engine = greenest(fog, (0, 4.2))[1] / max(greenest(clear, (0, 4.2))[1], .001)
            must(.25 < engine < .55, f'the fog leaves {engine:.2f} of the cube of the engine')
            behind = fog.pictures['end'].at((6, 1, 0))[0] ** 2.2
            for renderer, place in zip(renderers, PLACES):
                before, after = greenest(clear, place), greenest(fog, place)
                must(before[1] > .1, f'{renderer}, {blend}, without fog is drawn: {before}')
                left = after[1] / before[1]
                mixed = 2.2 if fog.column == 'godot.gl_compatibility' else 1   # it blends the stored values
                red = {'alpha': (.5 * behind ** (1 / mixed) + .5 * ((1 - engine) * .5) ** (1 / mixed)) ** mixed, 'additive': behind, 'opaque': (1 - engine) * .5}[blend]
                if abs(left - engine) > .07 or abs(after[0] - red) > .06:
                    wrong.append(f'{renderer} {blend}: {left:.2f} of it is left, red {after[0]:.2f} and not {red:.2f}')
    for name in [name for name in records if name.startswith('off') and 'fog' in name.split()]:
        clear, fog = records[name.replace('fog', 'clear')], records[name]
        for renderer, place in zip(OFF, PLACES):
            before, after = greenest(clear, place), greenest(fog, place)
            must(before[1] > .1, f'{renderer}, {name}, without fog is drawn: {before}')
            if abs(after[1] / before[1] - 1) > .07:
                wrong.append(f'{renderer} without Receive Fog, {name}: {after[1] / before[1]:.2f} of it is left')
    must(not wrong, '; '.join(wrong))
