"""A light, and a card of the CPU in a render-target slot, follow the camera of its effect, which the game may give it, and not the one on the screen (#647, docs/site/render-graph.md, Camera used
for Render View).

Each has its full radius for a camera to the right of the effect and none for one to the left. The camera of the picture is on one side and the camera
of the effect on the other. Without a camera of its own the effect takes the one of the picture."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

WITHOUT = {'unreal': 'the player has no camera of the effect yet'}


def view(x: float) -> View:
    return View(14, (x, 10, 0), (x, 0, 0), size=200, white=True, sun=())


def scene(name: str, picture: float, effect: float = 0) -> Scene:
    only = {} if name in NAMES else {'also': LIMITED}
    made = Scene(f'draw-order/{name}.lfxp', position=(0, .5, 0), view=view(picture), manual_root=name in NAMES, plays=False, **only)
    made = (made.effect_camera(view(effect)) if effect else made).play()
    if name != SLOT:
        return made.step(40, rendered=True).picture('end')
    made.read('0')   # Unreal makes it in Play
    for step in range(1, STEPS):
        made.step(rendered=True).read(str(step))
    return made


NAMES = 'per-view-light', 'per-view-gpu-light'
SLOT, STEPS = 'per-view-slot-metaball', 20   # its surface is made on the CPU, once for all cameras, and given to the engine only when the balls have moved
SCENES = {f'{name}, {how}': scene(name, *cameras) for name in (*NAMES, SLOT)
          for how, cameras in {'right': (3,), 'left': (-3,), 'left, effect right': (-3, 3), 'right, effect left': (3, -3)}.items()}


def shows(name: str) -> bool:
    return name.endswith((', right', 'effect right'))


def check(records: dict[str, Record]) -> None:
    wrong = []
    drawn = {name: max(record[str(step)].effects[0].drawn for step in range(STEPS)) for name, record in records.items() if name.startswith(SLOT)}
    empty = max((number for name, number in drawn.items() if not shows(name)), default=0)   # a surface without triangles may have a place, which counts too
    for name, record in records.items():
        seen = shows(name)
        if name.startswith(SLOT):
            if seen and drawn[name] <= 4 * empty:
                wrong.append(f'{name}: of the surface is drawn {drawn[name]}, and {empty} of one that is not there')
            continue
        brightest = max(record.pictures['end'].bright())
        if (brightest > .1) != seen:
            wrong.append(f'{name}: the brightest pixel is {brightest:.2f}')
    must(not wrong, '; '.join(wrong))
