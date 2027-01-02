"""What an effect loses is told once with its limit, also when an engine does not look in every frame (#109, #128, docs/design/limits-and-costs.md).

An engine looks for losses in the first frame, four times a second and before the effect goes. Here one Signal with a value is taken between two frames, and the
game sends two, five frames after the start: between two looks. Once the effect goes on, once the game stops it before the next frame. Nothing is told where the
limit is not reached."""
from liberatools.engine_tests import Effect, Record, Scene, must

FIXTURE, LIMIT, EARLY, LOOK = 'effect-node/scope-draws.lfxp', 'game-signal-values-per-frame', 5, 20


def scene(allowed: int) -> Scene:
    effect = Effect(FIXTURE, profile=f'[limits]\nsignalValuesPerFrame = {allowed}\n')
    return Scene(effect).step(EARLY).signal('place', -3, 0, 0, answer='first').signal('place', 3, 0, 0, answer='second')


SCENES = {'goes on': scene(1).step(LOOK), 'is stopped': scene(1).stop().step(LOOK), 'has room': scene(2).step(LOOK)}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        found, wanted = sum(LIMIT in text for text in record.told), int(name != 'has room')
        if found != wanted:
            wrong.append(f'{name}: the loss is told {found} times, not {wanted}: {record.told}')
    must(not wrong, '; '.join(wrong))
