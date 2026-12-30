"""An effect in an Effect node looks like the same effect on an owner that stands there, and a ribbon 1000 m away like a near one (#377, #408).

Pairs of plays that must give the same picture (placed-pictures.txt): Point Sets, topologies and constraints on an owner at a place, and in an effect
whose Effect node has the Matrix of that place; a half transparent GPU ribbon and GPU points at the origin and 1000 m from it, without
dots where the pieces meet."""
import math

from liberatools.engine_tests import Record, Scene, View, must

PLACE, FAR = (30, 2, -20), (1000, 0, 1000)
SIDE, SLOPE = 640, math.radians(25)
PAIRS = {'far-ribbon': (90, 3.6, (0, 0, 0)), 'far-points': (90, 3.6, (0, 0, 0)), 'DirectRubberBand': (60, 3, (0, -.1, 0)), 'CpuGlowTrails': (90, 5, (0, 1, 0)),
         'CpuConstraintRope': (90, 3, (-1, -.4, 0)), 'CpuConstraintCloth': (90, 2.4, (0, -.1, 0)), 'GpuPointSetBand': (90, 6, (.8, 1.8, 0))}   # frames, metres, middle


def seen(pair: str, how: str) -> Scene:
    frames, metres, middle = PAIRS[pair]
    away = {'near': (0, 0, 0), 'far': FAR}.get(how, PLACE)
    at = tuple(a + b for a, b in zip(away, middle))
    eye = (at[0], at[1] + 10 * math.sin(SLOPE), at[2] - 10 * math.cos(SLOPE))
    return Scene(f'effect-node/{pair}-{how}.lfxp', position=PLACE if how == 'alone' else (0, 0, 0), manual_root=how in ('near', 'far') or pair == 'GpuPointSetBand',
                 view=View(metres, eye, at, (0, 1, 0), size=SIDE)).step(1, seconds=0).step(frames, rendered=True).picture('end')


def ways(pair: str) -> tuple[str, str]:
    return ('near', 'far') if pair.startswith('far') else ('alone', 'placed')


SCENES = {f'{pair} {how}': seen(pair, how) for pair in PAIRS for how in ways(pair)}


def dots(picture: list[float]) -> int:
    """Pixels far darker or far brighter than all four neighbours, inside the shape."""
    count = 0
    for at, value in enumerate(picture):
        if at < SIDE or at >= SIDE * (SIDE - 1) or not 0 < at % SIDE < SIDE - 1:
            continue
        beside = picture[at - 1], picture[at + 1], picture[at - SIDE], picture[at + SIDE]
        count += min(beside) > .1 and not min(beside) - .08 <= value <= max(beside) + .08
    return count


def check(records: dict[str, Record]) -> None:
    for pair in PAIRS:
        one, other = (records[f'{pair} {how}'].pictures['end'].bright() for how in ways(pair))
        drawn = sum(max(a, b) > .1 for a, b in zip(one, other))
        apart = sum(abs(a - b) > .1 for a, b in zip(one, other))
        must(drawn > 300, f'{pair} is drawn: {drawn} pixels')
        must(apart * 50 <= drawn, f'{pair} looks the same in both plays: {apart} of {drawn} pixels differ')
        must(dots(other) <= dots(one) + 10, f'{pair}: the second play has no dots of its own: {dots(one)}, {dots(other)}')
