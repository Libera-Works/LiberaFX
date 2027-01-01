"""An effect is not seen while its owner is hidden, nor while its own component or node is, and it goes on (docs/site/engine-differences.md).

One effect for each renderer, in columns of 2 m, and five lights over a white floor."""
from liberatools.engine_tests import LIMITED, Effect, Picture, Record, Scene, View, must

WITHOUT = {'unity': 'a GameObject has no switch that only hides it: an effect whose GameObject is off ends'}
CPU, GPU = ([f'{side}-{renderer}' for renderer in ('sprite', 'model', 'ribbon', 'metaball')] for side in ('direct', 'gpu'))
PIXELS = 20   # for a metre
LIGHTS = ('lights', 'lights-gpu')


def scene(effects: list, view: View, also: tuple = ()) -> Scene:
    made = Scene(*effects, view=view, also=also).step(80, rendered=True).picture('shown')
    for what in ('owner', 'effect'):
        for turn, when in ((what, f'{what} hidden'), ('', f'{what} shown again')):
            for of in range(len(effects)):
                made.hide(turn, of=of)
            made.step(3 if turn else 10, rendered=True).picture(when)   # a light of a GPU particle comes back from the card first
    return made.read('end')


def row(names: list[str]) -> list[Effect]:
    return [Effect(f'material-parameters/light-{name}.lfxp', position=(2 * index - len(names) + 1, 0, 0)) for index, name in enumerate(names)]


def front(names: list[str]) -> View:
    return View(2 * len(names), (0, 0, -10), (0, 0, 0), (0, 1, 0), size=2 * len(names) * PIXELS)


SCENES = {'CPU': scene(row(CPU), front(CPU), LIMITED), 'GPU': scene(row(GPU), front(GPU))} | {
    name: scene([Effect(f'visual-check/{name}.lfxp', position=(0, 1, 0))], View(12, white=True, sun=()), ('godot.gl_compatibility',) if name == 'lights' else ()) for name in LIGHTS}


def lit(picture: Picture, column: int, columns: int) -> int:
    """So many pixels of the column are not black."""
    wide = picture.size // columns
    return sum(value > .05 for at, value in enumerate(picture.bright()) if at % picture.size // wide == column)


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        if name in LIGHTS and record.column == 'unreal.forward':
            continue   # it draws no engine lights in the view of a camera without perspective (lights.py)
        effects = {'CPU': CPU, 'GPU': GPU}.get(name, [name])
        for column, effect in enumerate(effects):
            for when, picture in record.pictures.items():
                pixels = lit(picture, column, len(effects))
                if pixels > 0 if when.endswith('hidden') else pixels < 8:
                    wrong.append(f'{effect}, {when}: {pixels} pixels')
        must(all(state.playing for state in record['end'].effects), f'{name}: a hidden effect goes on')
    must(not wrong, f'{len(wrong)} wrong: ' + '; '.join(wrong[:12]))
