"""What lies outside the box of its renderer is not drawn, and a Fixed box goes along with the owner (docs/design/bounds.md).

The particles are born at the middle of the world, wherever their owner stands. It jumps 40 m to the right and back. The box of bounds-cpu-auto is measured
around the particles; the Fixed box of the others leaves with the owner, and the camera that looks at the particles draws nothing. How large a box is, is
counted in Core. A box need not be exact: Unity and Unreal make it larger, for the draw order."""
from liberatools.engine_tests import Record, Scene, View, must

SCENES = {name: Scene(f'bounds/{name}.lfxp', view=View(12, (0, 2, -30), (0, 2, 0), (0, 1, 0), size=200)).step(60, rendered=True).picture('here')
          .place((40, 0, 0)).step(2, rendered=True).picture('away').place((0, 0, 0)).step(2, rendered=True).picture('back')
          for name in ('bounds-cpu-auto', 'bounds-cpu-fixed', 'bounds-gpu-fixed')}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        seen = {when: sum(value > .05 for value in picture.bright()) for when, picture in record.pictures.items()}
        if min(seen['here'], seen['back']) < 40 or (seen['away'] > 40) != (name == 'bounds-cpu-auto') or 0 < seen['away'] <= 40:
            wrong.append(f'{name}: pixels of the particles with the owner here, away and back again: {seen}')
    must(not wrong, '; '.join(wrong))
