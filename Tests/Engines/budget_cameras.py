"""The budget of the platform profile keeps the effect that is nearest to any camera of the game, also one that draws into a texture (#233, #647, docs/design/quality-lod.md).

Two sprites, 40 m apart, and a budget of one effect. The first camera looks at the left one from 10 m away. A second camera, 5 m from the right one,
makes the right one the nearest. An engine may know that camera only from its second frame on, and an effect that is hidden stays so for half a second."""
from liberatools.engine_tests import Effect, Picture, Record, Scene, View, must

ONE, LEFT, RIGHT = '[limits]\nbudgetEffects = 1\n', -20, 20


def camera(x: float, away: float) -> View:
    return View(4, (x, 0, -away), (x, 0, 0), (0, 1, 0), size=160)


def scene(second: View | None = None) -> Scene:
    sprites = (Effect('material-parameters/light-direct-sprite.lfxp', position=(x, 0, 0), profile=ONE) for x in (LEFT, RIGHT))
    return Scene(*sprites, view=camera(LEFT, 10), beside=second).step(45, rendered=True).picture('end')


SCENES = {'one camera': scene(), 'a second one': scene(camera(RIGHT, 5))}


def seen(picture: Picture) -> bool:
    return max(picture.bright()) > .05


def check(records: dict[str, Record]) -> None:
    must(seen(records['one camera'].pictures['end']), 'one camera: the left effect is the nearest, and it is not seen')
    second = records['a second one']
    must(not seen(second.pictures['end']) and seen(second.beside['end']), 'with a camera near the right effect that one is the nearest, and it is not the one that is seen')
