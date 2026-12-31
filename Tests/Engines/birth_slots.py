"""Births on the GPU take the places after the last one, over the end of the buffer, and none from a particle that still lives (#574).

gpu-children-small has 256 places and 128 births a second that live for 2 s, a whole turn of the buffer: some are left out. gpu-children-sorted has 4096
places and 300 births a second, so all of them are free. A record knows a particle by its place, from 1. After the first step every one is born
at its own time within the step (#624)."""
from liberatools.engine_tests import Effect, Record, Scene, must

LIFE, STEPS = 2, 40
KINDS = {'gpu-children-small': (256, 128, .0705), 'gpu-children-sorted': (4096, 300, .2107)}   # places, births a second, seconds of a step
SCENES = {}
for name, (places, _, delta) in KINDS.items():
    SCENES[name] = Scene(Effect(f'draw-order/{name}.lfxp', gpu={'node': places})).step(1).signal_at('Child', (0, 0, 0))
    for number in range(1, STEPS + 1):
        SCENES[name].step(1, seconds=delta, rendered=True).read(str(number))


def wanted(places: int, rate: float, delta: float) -> list[set[int]]:
    """The places, from 1, of the particles that live after each step."""
    slots, born, found = {}, 0, []
    for number in range(1, STEPS + 1):
        until = int(rate * delta * number + .001)
        lived = lambda birth: delta * number - (birth + 1) / rate if number > 1 else 0
        new = {birth % places: (birth % places + 1, LIFE - lived(birth)) for birth in range(born, until) if birth % places not in slots}   # a place gets free at the end of a step
        slots, born = {slot: (birth, left - delta) for slot, (birth, left) in slots.items() if left - delta > delta * .05} | new, until   # a life ends in the step that ends within 1/20 of a step of it (#562)
        found.append({birth for birth, _ in slots.values()})
    return found


def check(records: dict[str, Record]) -> None:
    for name, (places, rate, delta) in KINDS.items():
        for number, living in enumerate(wanted(places, rate, delta), 1):
            found = set(records[name][str(number)].gpu['node'])
            must(found == living, f'{name}, step {number}: only these live too many {sorted(found - living)[:8]}, and these are missing {sorted(living - found)[:8]}, of {len(living)}')
