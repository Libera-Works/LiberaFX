"""The wind that an effect has left in the air does not blow on in the next scene of the game (#647, docs/site/fields.md, Linger).

The effect blows 3 m/s2 up in a box of 3 m for a second and stops. Its wind stays and gets weaker with the 5 s of its Linger, until the game goes to
another scene. A second effect, which has no wind, plays on."""
from liberatools.engine_tests import Effect, Record, Scene, must

WITHOUT = {'unreal': 'a level has a world of its own there; the player does not change the level yet'}
SCENES = {'a wind that lingers': Scene(Effect('wf/preview-linger.lfxp'), Effect('gameio/Places.lfxp', position=(9, 0, 0))).receiver('wind', ('Libera.Wind',), [(.5, 0, .5)]).step(60).stop().step(6).read('left behind')
          .change_scene().step(3).read('next scene')}


def check(records: dict[str, Record]) -> None:
    left, later = (records['a wind that lingers'][when].felt['wind'][0].force[1] for when in ('left behind', 'next scene'))
    must(left > .5, f'after the effect its wind is still there: {left:.3f} m/s2')
    must(abs(later) < 1e-6, f'in the next scene there is no wind, not {later:.3f} m/s2 of {left:.3f}')
