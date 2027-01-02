"""A fluid in toon style: a masked Procedural Material with Toon Shading reads the smoke of a Fluid 2D (docs/site/fluid.md).

The smoke is cut out cleanly and has three flat tones. The light comes from the left, so the lightest tone stands left of the darkest one."""
from liberatools.engine_tests import Record, Scene, View, must

SCENES = {'smoke': Scene('f2d/toon.lfxp', view=View(1.2, (1, 2, -2), (1, 2, 3), (0, 1, 0), size=240)).step(60, rendered=True).picture('end')}


def tones(values: list[float], near: float = .03) -> list[float]:
    """The brightnesses that many pixels share, from dark to light."""
    levels, found = [0] * 256, []
    for value in values:
        levels[round(value * 255)] += 1
    reach = round(near * 255)
    while True:
        around = [sum(levels[max(0, level - reach):level + reach + 1]) for level in range(256)]
        best = max(range(256), key=lambda level: (around[level], levels[level]))
        if around[best] < .04 * len(values):
            return sorted(found)
        found.append(best / 255)
        levels[max(0, best - reach):best + reach + 1] = [0] * len(levels[max(0, best - reach):best + reach + 1])


def check(records: dict[str, Record]) -> None:
    picture = records['smoke'].pictures['end']
    bright = picture.bright()
    lit = [(value, at % picture.size) for at, value in enumerate(bright) if value > .02]
    must(.02 * len(bright) < len(lit) < .9 * len(bright), f'{len(lit)} of {len(bright)} pixels show smoke: the material does not read the fluid, or does not cut it out')
    found = tones([value for value, _ in lit])
    must(len(found) == 3, f'the smoke has the tones {[round(tone, 2) for tone in found]}, not three')
    flat = sum(any(abs(value - tone) <= .03 for tone in found) for value, _ in lit)
    must(flat > .85 * len(lit), f'{flat} of {len(lit)} pixels have one of the three tones; the others are between them')
    dark, light = (sum(places) / len(places) for places in ([x for value, x in lit if abs(value - tone) <= .03] for tone in (found[0], found[2])))
    must(light < dark - .02 * picture.size, f'the light comes from the left, but the light tone stands at {light:.0f} and the dark one at {dark:.0f} of {picture.size}')
