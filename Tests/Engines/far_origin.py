"""20 km and a million metres away from the origin of the world an effect looks as it does there (#144, docs/design/vm-typed-values.md).

Two cards of 1 m, seen from 10 m away: red 1 m in front of the owner, green 1 m behind it and yet over the red one, for it is
later in the Draw Stack. A model of the graphics card stands at the same place, too. The numbers of Unity's world have steps of 1/16 m at a million metres, so a card has no exact shape there."""
from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

SCENES = {name: Scene('draw-order/draw-order.lfxp', position=(x, 0, 0), view=View(5, (x + 2.5, 1.5, -10), (x, 0, 0), (0, 1, 0), size=240), also=LIMITED).step(4, rendered=True).picture('end')
          for name, x in (('at the origin', 0), ('20 km away', 2e4), ('a million metres away', 1e6))}

SCENES |= {f'model, {name}': Scene('material-parameters/sides-gpu-model-two.lfxp', position=(x, 0, 0), view=View(6, (x, 2, -10), (x, 2, 0), (0, 1, 0), size=240)).step(80, rendered=True).picture('end')
           for name, x in (('at the origin', 0), ('20 km away', 2e4), ('a million metres away', 1e6))}


def cards(picture: Picture) -> dict[str, tuple[int, float, float]]:
    """How many pixels each has, and their middle."""
    found = {'red': [], 'green': []}
    for y in range(picture.size):
        for x in range(picture.size):
            red, green, _ = picture.pixel(x, y)
            if max(red, green) > .6 and min(red, green) < .3:
                found['red' if red > green else 'green'].append((x, y))
    return {name: (len(all_), sum(x for x, _ in all_) / max(1, len(all_)), sum(y for _, y in all_) / max(1, len(all_))) for name, all_ in found.items()}


def check(records: dict[str, Record]) -> None:
    near = cards(records['at the origin'].pictures['end'])
    for where in list(SCENES)[1:3]:
        picture, far = records[where].pictures['end'], cards(records[where].pictures['end'])
        rough = records[where].engine == 'unity' and where.startswith('a million')
        for name, (count, x, y) in near.items():
            there, far_x, far_y = far[name]
            must(count > 200, f'the {name} card is drawn at the origin: {count} pixels')
            must(abs(there - count) < (.3 if rough else .1) * count and abs(far_x - x) < 6 and abs(far_y - y) < 6,
                 f'the {name} card, {where}, has {there} pixels around ({far_x:.1f}, {far_y:.1f}), not {count} around ({x:.1f}, {y:.1f})')
        both = [round((near['red'][lane] + near['green'][lane]) / 2) for lane in (1, 2)]
        color = picture.pixel(*both)
        must(color[1] > .6 > color[0], f'{where} the green card covers the red one, but {both} shows {color}')
    if 'model, at the origin' not in records:
        return
    lit = {name[7:]: [(x, y) for y in range(240) for x in range(240) if record.pictures['end'].pixel(x, y)[1] > .2] for name, record in records.items() if name.startswith('model')}
    middle = {name: (len(places), *(sum(place[axis] for place in places) / max(1, len(places)) for axis in (0, 1))) for name, places in lit.items()}
    count, x, y = middle['at the origin']
    must(count > 500, f'the models are drawn at the origin: {middle}')
    for name, (there, far_x, far_y) in middle.items():
        rough = records['model, at the origin'].engine == 'unity' and name.startswith('a million')
        must(abs(there - count) < (.3 if rough else .1) * count and abs(far_x - x) < 6 and abs(far_y - y) < 6, f'the models {name}: (pixels, their middle) {middle}')
