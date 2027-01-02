"""Of two decals at one place the one that the Draw Stack has last covers the other, and a higher Global Order wins over the stack (#647,
docs/site/decal-renderer.md)."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only',
           'godot.mobile': 'Godot Mobile draws the decals of a mesh in the order in which they reached it, and knows no other'}
LAST = {'stack-red': (1, 0, 0), 'stack-green': (0, 1, 0), 'global': (1, 0, 0), 'gpu-red': (1, 0, 0), 'gpu-white': (1, 1, 1)}
# Unity's Universal Render Pipeline sorts by the order that it read for the picture before, so only there the first picture is not asked.
SCENES = {name: Scene(f'draw-order/decal-{name}.lfxp', view=View(4, ground=True)).step(30, rendered=True).picture('first').step(rendered=True).picture('end')
          for name in LAST}


def check(records: dict[str, Record]) -> None:
    seen = {(name, picture): records[name].pictures[picture].at((.3, 0, .3)) for name in LAST
            for picture in (('end',) if records[name].column == 'unity.urp' else ('first', 'end'))}
    wrong = {shown: color for shown, color in seen.items() if [lane > .25 for lane in color] != [lane > .5 for lane in LAST[shown[0]]]}
    must(not wrong, f'these show another decal on top than {LAST}: {wrong}')
