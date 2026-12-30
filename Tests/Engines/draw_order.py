"""Cards are drawn in the order of the Draw Stack, an effect as a whole, and a higher Global Order over the rest (#130, docs/design/sort-order.md).

An effect is two cards of 1 m that face the camera: the first of its stack is 1 m nearer to the camera than its owner, the second 1 m farther, and yet the
second covers the first. Two effects, one behind the other, do not mix; the farther one with Global Order 1 covers the nearer one."""
from liberatools.engine_tests import LIMITED, Effect, Record, Scene, View, must

EYES = {'front': (0, .3, -10), 'oblique': (2.5, 1.5, -10), 'low': (-2, -1.2, -10)}
AT, SIZE, METRES = (0, 0, 1.5), 240, 5
COLORS = {'draw-order': ((1, 0, 0), (0, 1, 0)), 'draw-order-front': ((0, 0, 1), (1, 1, 0))}


def view(eye: str) -> View:
    return View(METRES, EYES[eye], AT, (0, 1, 0), size=SIZE)


def behind(eye: str) -> tuple:
    """0.45 m to the right and 3 m farther, as the camera sees it."""
    ahead = [a - b for a, b in zip(AT, EYES[eye])]
    size, side = sum(value * value for value in ahead) ** .5, (ahead[0] ** 2 + ahead[2] ** 2) ** .5
    right = ahead[2] / side, 0, -ahead[0] / side
    return tuple(.45 * a + 3 * b / size for a, b in zip(right, ahead))


def effects(kind: str, eye: str) -> list[tuple[str, tuple]]:
    """In the order in which they must be drawn."""
    near, far = ('draw-order', (0, 0, 0)), ('draw-order-front' if kind == 'global' else 'draw-order', behind(eye))
    return [near] if kind == 'single' else [near, far] if kind == 'global' else [far, near]


KINDS = ('single', 'row', 'global')
SCENES = {f'{kind} {eye}': Scene(*(Effect(f'draw-order/{name}.lfxp', position=place) for name, place in effects(kind, eye)), view=view(eye), also=LIMITED).step(4, rendered=True).picture('end')
          for kind in KINDS for eye in EYES}


def check(records: dict[str, Record]) -> None:
    for kind in KINDS:
        for eye in EYES:
            picture = records[f'{kind} {eye}'].pictures['end']
            cards = [(*picture.where((x, y, z + side)), color) for name, (x, y, z) in effects(kind, eye) for side, color in zip((-1, 1), COLORS[name])]
            half = SIZE / METRES / 2
            asked, wrong = 0, []
            for y in range(1, SIZE, 2):
                for x in range(1, SIZE, 2):
                    away = [half - max(abs(x + .5 - u), abs(y + .5 - v)) for u, v, _ in cards]
                    covering = [color for inside, (_, _, color) in zip(away, cards) if inside > 0]
                    if len(covering) < 2 or any(abs(inside) < 2 for inside in away):   # the edges
                        continue
                    asked += 1
                    if any(abs(a - b) > .25 for a, b in zip(picture.pixel(x, y), covering[-1])):
                        wrong.append(((x, y), picture.pixel(x, y), covering[-1]))
            must(asked >= 40, f'{kind}, {eye}: the cards cover each other: {asked} pixels')
            must(len(wrong) * 100 <= asked, f'{kind}, {eye}: {len(wrong)} of {asked} pixels show another card, first {wrong[:1]}')
