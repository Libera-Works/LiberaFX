"""GPU particles and fluids are sources of a World Field, a few frames late (#82, #377).

The Crystal counts the Ki within 4.5 m: Color = (.., inside, distance of the nearest, count). The particles come back from the GPU as
points; those of a placed effect belong to that effect and stand where it is, and so do its fluids."""
from liberatools.engine_tests import Effect, Record, Scene, cell, must

APART = None   # when the GPU's answer arrives is up to the engine
LONGEST = 180


def watch(scene: Scene) -> Scene:
    for frame in range(LONGEST):
        scene.step(rendered=True).read(str(frame))
    return scene


SCENES = {
    'beside': watch(Scene(Effect('wf/crystal-plain.lfxp', manual_root=True, cpu={'crystal': cell('wf/gpu-field.txt', 0, 2)}),
                          Effect('wf/gpu-ki.lfxp', manual_root=True, position=(2, 0, 0)))),
    'placed': watch(Scene('wf/gpu-field-placed.lfxp', manual_root=True, cpu={'crystal': cell('wf/gpu-field-placed.txt', 0, 2)})),
    'fluids': watch(Scene('wf/fluid-field-placed.lfxp', cpu={'crystal': cell('wf/fluid-field-placed.txt', 0, 2), 'outside': cell('wf/fluid-field-placed.txt', 0, 3)}))}


def seen(record: Record, role: str, count: int, distance: float | None = None) -> int:
    """The first frame in which the reader counts so many, the nearest so far away."""
    color = ()
    for frame in range(LONGEST):
        for particle in record[str(frame)].cpu[role].values():
            color = particle.color
            if abs(color[3] - count) < 1e-6 and (distance is None or abs(color[2] - distance) < .01):
                return frame
    must(False, f'{role} never counts {count} at {distance} m; at the end it reads {color}')


def check(records: dict[str, Record]) -> None:
    frame = seen(records['beside'], 'crystal', 1, 2)
    must(frame >= 1, 'what comes back from the GPU cannot be there at once')
    inside = next(iter(records['beside'][str(frame)].cpu['crystal'].values())).color[1]
    must(abs(inside - 1) < 1e-6, f'the point is inside, not {inside}')
    seen(records['placed'], 'crystal', 1, 2)
    seen(records['fluids'], 'crystal', 1, 3)
    seen(records['fluids'], 'outside', 2)
