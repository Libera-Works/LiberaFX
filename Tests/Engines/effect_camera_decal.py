"""A decal follows the camera of its effect, which the game may give it, and not the one on the screen (#647, docs/site/render-graph.md, Camera used
for Render View).

It has its full size for a camera to the right of the effect and none for one to the left. The camera of the picture is on one side and the camera
of the effect on the other. Without a camera of its own the effect takes the one of the picture."""
from liberatools.engine_tests import Record, Scene, View, must

WITHOUT = {'unity.builtin': 'Unity draws decals in the Universal Render Pipeline only',
           'unreal': 'the player has no camera of the effect yet'}


def view(x: float) -> View:
    return View(14, (x, 10, 0), (x, 0, 0), size=200, ground=True)


def scene(name: str, picture: float, effect: float = 0) -> Scene:
    made = Scene(f'draw-order/{name}.lfxp', view=view(picture), manual_root=True)
    return (made.effect_camera(view(effect)) if effect else made).step(40, rendered=True).picture('end')


NAMES = 'per-view-decal', 'per-view-gpu-decal'
SCENES = {f'{name}, {how}': scene(name, *cameras) for name in NAMES
          for how, cameras in {'right': (3,), 'left': (-3,), 'left, effect right': (-3, 3), 'right, effect left': (3, -3)}.items()}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        brightest = max(record.pictures['end'].bright())
        if (brightest > .1) != name.endswith((', right', 'effect right')):
            wrong.append(f'{name}: the brightest pixel is {brightest:.2f}')
    must(not wrong, '; '.join(wrong))
