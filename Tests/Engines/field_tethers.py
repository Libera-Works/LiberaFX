"""A Field remembers the particles that came in, and a Ribbon Renderer draws a line from its middle to each of them (#82, docs/site/topology.md).

The sample Field Tethers, and the same effect without its Ribbon Renderer. The lines lie within the Field; beyond it both pictures are the same."""
from liberatools.engine_tests import LIMITED, Record, Scene, View, must

SCENES = {name: Scene(f'topo/{name}.lfxp', view=View(16, (0, 6, -20), (0, 0, 0), (0, 1, 0), size=300)).step(120, rendered=True).picture('end') for name in ('field-tethers', 'field-tethers-plain')}


def check(records: dict[str, Record]) -> None:
    lines, plain = (records[name].pictures['end'] for name in ('field-tethers', 'field-tethers-plain'))
    changed = [(x, y) for y in range(300) for x in range(300) if max(abs(a - b) for a, b in zip(lines.pixel(x, y), plain.pixel(x, y))) > .05]
    must(sum(value > .05 for value in plain.bright()) > 200, 'the debris is drawn without the lines, too')
    must(len(changed) > 400, f'the lines are drawn: {len(changed)} pixels are not those without them')
    x, y = (sum(place[axis] for place in changed) / len(changed) for axis in (0, 1))
    must(abs(x - 150) < 8 and abs(y - 150) < 8, f'they go out from the middle of the Field: their middle is at ({x:.0f}, {y:.0f}) of 300 pixels')
    sides = [sum((a - 150) * u + (b - 150) * v > 10 for a, b in changed) for u, v in ((1, 0), (-1, 0), (0, 1), (0, -1))]
    must(min(sides) > 60, f'they go to all sides: {sides}')
