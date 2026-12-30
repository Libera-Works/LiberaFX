"""A decal fills its whole box and nothing beside it, and lies along it when it is turned (#175, #282, docs/site/decal-renderer.md).

A decal and a flat model of the same footprint, 2 x 0.5 m, are both turned by 30 degrees; the model shows which way that is."""
import math

from liberatools.engine_tests import LIMITED, Record, Scene, View, must

WITHOUT = {'unity.builtin': 'decals need the Universal Render Pipeline (docs/site/decal-renderer.md)'}
SCENES = {'above': Scene('visual-check/visual-check.lfxp', view=View(9, ground=True, size=450), also=LIMITED).step(30, rendered=True).picture('end')}


def check(records: dict[str, Record]) -> None:
    picture = records['above'].pictures['end']

    def part(middle: float, turn: float, inside: bool, channel: int) -> float:
        """Which part of the samples in the box (or in a frame 0.12 m around it) is drawn."""
        across, up = math.cos(math.radians(turn)), math.sin(math.radians(turn))
        places = [(u, v) for u in range(-112, 113, 4) for v in range(-37, 38, 3) if (abs(u) <= 96 and abs(v) <= 21) == inside and (inside or abs(u) >= 108 or abs(v) >= 33)]
        seen = [picture.at((middle + (u * across - v * up) / 100, 0, (u * up + v * across) / 100))[channel] > .1 for u, v in places]
        return sum(seen) / len(seen)
    turn = 30 if part(2.5, 30, True, 1) > part(2.5, -30, True, 1) else -30
    must(part(2.5, turn, True, 1) > .4, f'the model is drawn: {part(2.5, turn, True, 1):.2f} of its box')
    must(part(-2.5, turn, True, 0) == 1, f'the decal fills its box, which is turned as the model is: {part(-2.5, turn, True, 0):.3f} of it')
    must(part(-2.5, turn, False, 0) == 0, f'beside its box there is nothing of the decal: {part(-2.5, turn, False, 0):.3f} of a frame around it')
