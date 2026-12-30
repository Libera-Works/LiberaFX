"""A fake light brightens what the camera sees by the formula of docs/design/light-renderer.md, from CPU and from GPU particles (#150).

Five particles, 1 m apart along x and 1 m above a black floor, each a light of brightness 2 and radius 3 m. All of them shine, although the card
allows three engine lights. The settings of the engines for it, such as MSAA and the size of the sum, are a question for their own tests."""
import math

from liberatools.engine_tests import Record, Scene, View, must

BLACK = .4 * .2   # what the floor gives back of the light: nothing in the picture says how bright it is
SCENES = {name: Scene(f'visual-check/{name}.lfxp', position=(0, 1, 0), view=View(12, white=True, sun=(), size=240)).step(40, rendered=True).picture('lit')
          .stop().step(20, rendered=True).picture('stopped') for name in ('lights-fake', 'lights-gpu-fake')}


def light(x: float, z: float) -> float:
    total = 0
    for lamp in range(-3, 2):
        away = math.hypot(x - lamp, 1, z)
        total += BLACK * 2 * max(1 - (away / 3) ** 4, 0) ** 2 / away ** 2 * (1 / away + .25) / 1.25   # it goes a little around what it lights
    return total


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        for x in range(-6, 6):
            for z in range(-4, 5):
                seen, wanted = record.pictures['lit'].at((x, 0, z)), light(x, z)
                wanted = wanted * 12.92 if wanted <= .0031308 else 1.055 * wanted ** (1 / 2.4) - .055
                must(max(abs(value - wanted) for value in seen) < .03, f'{name}: at ({x}, {z}) the floor is {[round(value, 3) for value in seen]}, not {wanted:.3f}')
        must(max(record.pictures['stopped'].bright()) < .02, f'{name}: after Stop the floor is dark: {max(record.pictures["stopped"].bright())}')
