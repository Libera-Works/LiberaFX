"""A hit lights the tiles of a shield around its place first and then those further away, on an owner that is moved, turned and scaled (#348).

The sample HitShield. Two hits have waves of their own, and after a second the picture is the quiet one again."""
import math

from liberatools.engine_tests import Record, Scene, View, must

MIDDLE, SIZE = (5, 1, 0), 2 * 1.3   # the dome has a radius of 2 m, and its owner a scale of 1.3
FRONT, LOW, TOP, RIGHT = (0, .3, -1), (-.75, .35, -.56), (.1, .95, -.3), (.7, .45, -.55)


def on_shield(direction: tuple) -> tuple:
    return tuple(middle + SIZE * value / math.hypot(*direction) for middle, value in zip(MIDDLE, direction))


scene = Scene('samples/HitShield.lfxp', view=View(7, (5, 5, -9), (5, 2.4, 0), (0, 1, 0)), position=MIDDLE, turn=-60, scale=(1.3, 1.3, 1.3))
scene.step(3, rendered=True).picture('quiet').signal_at('ShieldHit', on_shield(LOW)).step(5, rendered=True).picture('hit').step(28, rendered=True).picture('later')
SCENES = {'shield': scene.signal_at('ShieldHit', on_shield(RIGHT)).step(5, rendered=True).picture('both').step(70, rendered=True).picture('after')}


def check(records: dict[str, Record]) -> None:
    pictures = records['shield'].pictures

    def light(when: str, direction: tuple) -> float:
        x, y = (int(value) for value in pictures[when].where(on_shield(direction)))
        return sum(sum(pictures[when].pixel(u, v)) for v in range(y - 13, y + 13) for u in range(x - 13, x + 13)) / 3 / 26 ** 2
    must(light('quiet', FRONT) > .03, f'the shield is seen without a hit: {light("quiet", FRONT):.3f}')
    at = {when: (light(when, LOW), light(when, TOP)) for when in ('quiet', 'hit', 'later')}
    must(at['hit'][0] > 1.5 * at['quiet'][0], f'the tiles light up where the hit was: (there, above) {at}')
    must(abs(at['hit'][1] - at['quiet'][1]) < .01, f'the wave has not come far yet: (there, above) {at}')
    must(at['later'][0] < at['hit'][0] and at['later'][1] > at['quiet'][1] + .01, f'the wave has gone on from the hit: (there, above) {at}')
    must(light('both', RIGHT) > 1.5 * light('quiet', RIGHT), f'the second hit has its own wave: {light("both", RIGHT):.3f}, quiet {light("quiet", RIGHT):.3f}')
    left = max(abs(a - b) for a, b in zip(pictures['after'].bright(), pictures['quiet'].bright()))
    must(left < .03, f'nothing is left of the hits, and the shield stays: {left:.3f}')
