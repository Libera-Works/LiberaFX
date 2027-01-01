"""A Field Receiver on a rigid body feels the wind in the centre of mass, where its force and the push of a Field reach the body (#647, docs/site/fields.md).

The body stands 0.5 m from the middle of the Gust, its centre of mass 1 m farther out, where the wind is weaker. Another Receiver is asked for
what blows at both places."""
from liberatools.engine_tests import Record, Scene, must

PLACE, MIDDLE, WIND = (.5, 0, 0), (1, 0, 0), ('Libera.Wind',)
SCENES = {'body': Scene('wf/gust.lfxp').body('ball', PLACE, middle=MIDDLE, feels=WIND).receiver('there', WIND, [PLACE, (1.5, 0, 0)]).step(6, rendered=True).step().read('soon')}


def check(records: dict[str, Record]) -> None:
    felt = records['body']['soon'].felt
    at_place, at_middle = (sample.force[1] for sample in felt['there'])
    found = felt['ball'][0].force[1]
    must(at_place > at_middle + .3 > .3, f'the wind gets weaker: {at_place}, {at_middle}')
    must(abs(found - at_middle) < .05, f'the body feels {found}, and at its centre of mass blows {at_middle} (at its place {at_place})')
