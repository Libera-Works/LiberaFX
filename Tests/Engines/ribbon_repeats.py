"""A ribbon whose UV mode is Tile shows a fluid's picture again in every repeat, whatever the picture says of its own edges (#647, docs/site/ribbon-renderer.md)."""
from liberatools.engine_tests import Record, Scene, View, must

SCENES = {name: Scene(f'f2d/{name}.lfxp', view=View(120, (0, 0, -200), (0, 0, 0), (0, 1, 0), size=200)).step(90, rendered=True).picture('end')
          for name in ('generated-ribbon', 'generated-ribbon-tile')}


def check(records: dict[str, Record]) -> None:
    once, twice = (record.pictures['end'] for record in records.values())
    half = twice.size // 2
    lit = [sum(max(twice.pixel(x, y)) > .051 for y in range(twice.size) for x in side) for side in (range(half), range(half, twice.size))]
    all_of_it = sum(value > .051 for value in once.bright())
    must(all_of_it > 1000, f'the ribbon with the picture once is drawn: {all_of_it} pixels')
    must(all(abs(part - all_of_it / 2) < .1 * all_of_it for part in lit), f'each repeat is the picture in half its width, {all_of_it / 2:.0f} pixels: {lit}')
