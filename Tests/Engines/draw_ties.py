"""Draws of one effect that sort from one point are drawn in the order of its Draw Stack, which is one list: the effect's, then those of its Spawnable
Groups, and a Sort Group after the one before it (#647, docs/design/sort-order.md).

The cards of draw_order.py, one 1 m nearer to the camera than the owner and one 1 m farther, are in two Sort Groups with one Global Order, or one of them is in
a Spawnable Group. The later one covers the other: the farther one too, and whichever the graph names first. And a sample whose sparks and dust lie over
each other, the dust in a Spawnable Group: it looks as with the dust's Global Order raised, and not as with it lowered."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SIZE, METRES = 240, 5
VIEW = View(METRES, (2.5, 1.5, -10), (0, 0, 0), (0, 1, 0), size=SIZE)
CARDS = {'near': ((0, 0, -1), (1, 0, 0)), 'far': ((0, 0, 1), (0, 1, 0))}
LAST = {'tie-groups': 'far', 'tie-groups-turned': 'far', 'tie-group-far': 'far', 'tie-group-near': 'near'}
BLAST = ('tie-blast', 'tie-blast-over', 'tie-blast-under')

SCENES = {name: Scene(f'draw-order/{name}.lfxp', view=VIEW, also=LIMITED).step(4, rendered=True).picture('end') for name in LAST}
SCENES |= {name: Scene(f'draw-order/{name}.lfxp', view=View(8, (0, 5, -12), (0, 0, 0), (0, 1, 0), size=SIZE)).step(30, seconds=1 / 60, rendered=True).picture('end')
           for name in BLAST}


def apart(one, other) -> int:
    """How many pixels are clearly not the same."""
    return sum(any(abs(a - b) > .04 for a, b in zip(one.pixel(x, y), other.pixel(x, y))) for y in range(SIZE) for x in range(SIZE))


def check(records: dict[str, Record]) -> None:
    half = SIZE / METRES / 2
    for name, last in LAST.items():
        picture = records[name].pictures['end']
        places = [picture.where(place) for place, _ in CARDS.values()]
        both = [(x, y) for y in range(SIZE) for x in range(SIZE) if all(max(abs(x + .5 - u), abs(y + .5 - v)) < half - 2 for u, v in places)]
        must(len(both) >= 400, f'{name}: the cards cover each other: {len(both)} pixels')
        wrong = [(at, picture.pixel(*at)) for at in both if any(abs(a - b) > .25 for a, b in zip(picture.pixel(*at), CARDS[last][1]))]
        must(len(wrong) * 100 <= len(both), f'{name}: {len(wrong)} of {len(both)} pixels do not show the card that is last in the stack, first {wrong[:1]}')
    if BLAST[0] not in records:
        return  # a limited renderer plays the cards only
    as_it_is, over, under = (records[name].pictures['end'] for name in BLAST)
    differ = apart(over, under)
    must(differ >= 200, f'the order of sparks and dust can be seen: {differ} pixels')
    must(apart(as_it_is, over) * 20 <= differ, f'the dust is over the sparks: {apart(as_it_is, over)} pixels are not as with a raised Global Order, '
         f'{apart(as_it_is, under)} not as with a lowered one')
