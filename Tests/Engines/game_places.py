"""A place and a direction of the engine's world mean the same in every engine, and bare numbers stay as they are (#290, #647, docs/site/game-io.md).

Places: "where" is a World Position and "point" a plain Vector3; "relative" is where as the effect sees it, from the place of its owner, and "pointOut" is
point. Each is set with what the engine has for it: a World Position by its type, a place or a direction for a plain Vector3 by saying so."""
from liberatools.engine_tests import Record, Scene, distance, must

OWNER, PLACE, ALONG, NUMBERS = (5, 2, -3), (1.25, -3.5, 5.5), (.48, -.6, .64), (1, 2, 3)
SCENES = {'places': Scene('gameio/Places.lfxp', position=OWNER, values=('relative', 'pointOut')).set_place('where', PLACE).set_place('point', PLACE, 'place').step(2).read('place')
          .set_place('point', ALONG, 'direction').step(2).read('direction').set('point', *NUMBERS).step(2).read('numbers')}


def check(records: dict[str, Record]) -> None:
    for name, wanted in (('place', PLACE), ('direction', ALONG), ('numbers', NUMBERS)):
        values = records['places'][name].effects[0].values
        must(distance(values['pointOut'], wanted) < 1e-5, f'{name} for a Vector3: the effect has {values["pointOut"]}, not {wanted}')
        relative = tuple(a - b for a, b in zip(PLACE, OWNER))
        must(distance(values['relative'], relative) < 1e-5, f'{name}: the World Position is {values["relative"]} from the owner, not {relative}')
