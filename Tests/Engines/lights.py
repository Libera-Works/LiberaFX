"""A Light Renderer lights a floor by its Brightness and Radius, no more lights at once than allowed, and Stop leaves none (#150, docs/site/light-renderer.md).

Five particles, 1 m apart along x and 1 m above a white floor, each a light of brightness 2 and radius 3 m; three are lights at once, those with the
lowest ids: x = -3, -2 and -1. A light of 1 lights the floor 1 m below it to white, the square of the distance weakens it, and at the radius nothing is left."""
import math

from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unreal.forward': "Unreal's Forward renderer lights nothing with engine lights in the view of a camera without perspective"}
LIGHTS, BRIGHTNESS, RADIUS = (-3, -2, -1), 2, 3
SCENES = {name: Scene(f'visual-check/{name}.lfxp', position=(0, 1, 0), view=View(12, white=True, sun=()), also=('godot.gl_compatibility',) if name == 'lights' else ()).step(40, rendered=True).picture('lit')
          .stop().step(20, rendered=True).picture('stopped') for name in ('lights', 'lights-gpu')}


def light(x: float, z: float) -> float:
    """What the floor gets there, linear."""
    total = 0
    for lamp in LIGHTS:
        away = math.hypot(x - lamp, 1, z)
        total += BRIGHTNESS * max(1 - (away / RADIUS) ** 4, 0) ** 2 / away ** 2 / away
    return total


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        near = .12 if record.column == 'unity.builtin' else .03   # its lights get weaker with the distance in their own way
        lit, stopped = record.pictures['lit'], record.pictures['stopped']
        for x, z in ((-2, 2), (-4.5, 0), (1, 0), (0, 1), (-3, -1.8), (4, 0), (-2, 4)):
            seen, wanted = lit.at((x, 0, z)), light(x, z)
            wanted = min(1, wanted * 12.92 if wanted <= .0031308 else 1.055 * wanted ** (1 / 2.4) - .055)
            must(max(abs(value - wanted) for value in seen) < near, f'{name}: at ({x}, {z}) the floor is {[round(value, 3) for value in seen]}, not {wanted:.3f}')
        must(max(stopped.bright()) < .02, f'{name}: after Stop the floor is dark: {max(stopped.bright())}')
