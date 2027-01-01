"""A game has one platform profile, whichever effect brings it, and a second one that says something else is told and not used (#233, docs/design/quality-lod.md).

Two sprites, 4 m apart, and a budget of one effect: it is the same whether the first or the second effect brings the profile, or both."""
from liberatools.engine_tests import Effect, Picture, Record, Scene, View, must

WITHOUT = {'unreal': 'the profile is a setting of the project, an effect cannot bring one'}
ONE, TWO = '[limits]\nbudgetEffects = 1\n', '[limits]\nbudgetEffects = 2\n'
# Who brings what, and how many of the two are seen
WANTED = {'nobody': ('', '', 2), 'the first': (ONE, '', 1), 'the second': ('', ONE, 1), 'both the same': (ONE, ONE, 1), 'two profiles': (ONE, TWO, 1), 'two profiles, turned': (TWO, ONE, 2)}
SCENES = {name: Scene(*(Effect('material-parameters/light-direct-sprite.lfxp', position=(x, 0, 0), profile=profile) for x, profile in ((-2, first), (2, second))),
                      view=View(8, (0, 0, -10), (0, 0, 0), (0, 1, 0), size=160)).step(10, rendered=True).picture('end')
          for name, (first, second, _) in WANTED.items()}


def seen(picture: Picture) -> int:
    bright = picture.bright()
    return sum(any(value > .05 for at, value in enumerate(bright) if (at % picture.size >= picture.size // 2) == right) for right in (False, True))


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        drawn, wanted = seen(record.pictures['end']), WANTED[name][2]
        if drawn != wanted:
            wrong.append(f'{name}: {drawn} effects are seen, not {wanted}')
        told = [text for text in record.told if 'profile' in text]
        if len(told) != name.startswith('two'):
            wrong.append(f'{name}: {len(told)} warnings about the profile {told}')
    must(not wrong, '; '.join(wrong))
