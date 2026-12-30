"""Double sided of a Procedural Material, off and on, for every renderer (docs/site/procedural-resources.md).

Green 0.5 with opacity 0.5. Of a closed shape, a model or a metaball, one sees one layer, and two with Double sided. Sprites and ribbons turn to the
camera and are one layer in both, from the front and from behind, also on an owner that is mirrored: with Double sided off none of them may show its hidden back."""
from collections import Counter

from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

RENDERERS = [f'{side}-{shape}' for side in ('cpu', 'gpu', 'direct') for shape in ('sprite', 'model', 'metaball')] + ['gpu-ribbon', 'direct-ribbon']
LOOKS = {'front': (-10, 1), 'behind': (10, 1), 'mirrored': (-10, -1)}
SCENES = {f'{renderer} {sides} {look}': Scene(Effect(f'material-parameters/sides-{renderer}-{sides}.lfxp', scale=(owner, 1, 1)), view=View(6, (0, 2, z), (0, 2, 0), (0, 1, 0), size=120),
                                             also=() if 'gpu' in renderer else LIMITED).step(80, rendered=True).picture('end')
          for renderer in RENDERERS for sides in ('one', 'two') for look, (z, owner) in LOOKS.items()}
LAYERS = {1: 137, 2: 165}   # (0, 0.25, 0) and (0, 0.375, 0) on the screen
COMPATIBILITY = {1: 94, 2: 141}   # mixes them as sRGB values (docs/site/godot-compatibility.md#colours)


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        renderer, sides, _ = name.split()
        layers = 2 if sides == 'two' and renderer.endswith(('model', 'metaball')) else 1
        wanted = (COMPATIBILITY if record.column == 'godot.gl_compatibility' else LAYERS)[layers]
        picture = record.pictures['end']
        greens = Counter(round(picture.pixel(x, y)[1] * 255) for y in range(picture.size) for x in range(picture.size))
        del greens[0]
        if not greens or any(abs(green - wanted) > 2 for green, count in greens.items() if count > 5) or sum(greens.values()) < 10:
            wrong.append(f'{name}: {dict(greens.most_common(3))} pixels, not {layers} layer(s) of {wanted}')
    must(not wrong, f'{len(wrong)} wrong: ' + '; '.join(wrong[:10]))
