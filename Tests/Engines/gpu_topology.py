"""The GPU joins its particles by every rule, and the drawing gets the numbers (#89, #92, #186, #301, #409, #479, docs/design/gpu-topology.md).

Trail, Chain, Radial, the rules of the CPU, two Custom Topologies, a Chain that is closed to a loop, one that a Direct Draw puts elsewhere, one
with seven points between two particles, and the lines of a box and of a ball. Of each the numbers and the first 256 points are read."""
import math

from liberatools.engine_tests import Record, Scene, Topology, distance, must

NAMES = ('gpu-trail', 'gpu-chain', 'gpu-radial', 'gpu-spatial', 'gpu-shortest-path', 'gpu-propagation', 'gpu-sequential', 'gpu-filtered', 'gpu-custom',
         'gpu-custom-nearest', 'gpu-chain-loop', 'gpu-chain-placed', 'gpu-interpolated', 'gpu-surface', 'gpu-seams')
LINES = {'gpu-surface': 120, 'gpu-seams': 18}   # the edges of a ball between 42 particles, of a box between 8
PLACED = (1000, 0, 500)
PIECES = 8
SCENES = {name: Scene(f'topo/{name}.lfxp', manual_root=True, names='topo/gpu-topology.txt', gpu={name: 0}, topologies=(name,)).step(30).read('end') for name in NAMES}


def one_line(name: str, record: Record) -> Topology:
    lines = record['end'].topologies[name]
    must(len(lines) == 1, f'{name}: {len(lines)} lines')
    return lines[0]


def looped(line: Topology) -> int:
    """#186: the last point of a closed strip is the first one again, with u at the length of the loop."""
    closed = 0
    for index, first in enumerate(line.firsts):
        last = line.lasts[index]
        if first == index and line.closed[index] and last < len(line.places):
            closed += 1
            must(line.places[last] == line.places[index] and abs(line.along[last] - 1) < 1e-4, f'the strip at {index} is closed at {last}: {line.places[last]}, u {line.along[last]}')
    return closed


def between(line: Topology) -> int:
    """#409: Interpolate (Linear) puts points on the straight line between two particles."""
    added = 0
    for index, first in enumerate(line.firsts):
        step = (index - first) % PIECES
        start = index - step
        if step and start + PIECES < len(line.places):
            a, b, here = line.places[start], line.places[start + PIECES], line.places[index]
            wanted = tuple(p + (q - p) * step / PIECES for p, q in zip(a, b))
            must(distance(here, wanted) <= 1e-3 + 1e-4 * distance(a, b), f'point {index} lies between its particles: {here}, not {wanted}')
            added += distance(a, b) > 1e-3
    return added


def check(records: dict[str, Record]) -> None:
    middle = {}
    for name, record in records.items():
        line = one_line(name, record)
        told = f'{name}: {line.points} points, {line.segments} lines, {line.vertices} vertices, {line.instances} instances'
        must(line.drawn, f'{told}: the drawing gets the numbers')
        must(line.points >= 2 and 1 <= line.segments < line.points, told)
        must(line.vertices == line.segments * 6 and line.instances == 1, f'{told}: six vertices for each')
        if name in LINES:
            must(line.segments == LINES[name] and line.points == 2 * LINES[name], told)
        for index, (place, width) in enumerate(zip(line.places, line.widths)):
            must(all(map(math.isfinite, place)) and width >= 0, f'{name}: point {index} is at {place}, {width} wide')
            must(line.along[index] >= -1e-4, f'{name}: u runs along the strip: {line.along[index]} at {index}')
            must(line.spares[index] == 0 or 2 <= line.spares[index] < 4, f'{name}: the spare side direction of {index} is {line.spares[index]}')   # #301
        middle[name] = [sum(axis) / len(line.places) for axis in zip(*line.places)]
    lines = {name: one_line(name, record) for name, record in records.items()}
    must(any(lines['gpu-chain'].spares), 'the Chain keeps spare side directions')
    must(looped(lines['gpu-chain-loop']) >= 1, 'the Loop closes its strips')
    must(lines['gpu-interpolated'].segments % PIECES == 0 and between(lines['gpu-interpolated']) >= PIECES - 1, 'Interpolate puts points between the particles')
    away = [a - b for a, b in zip(middle['gpu-chain-placed'], middle['gpu-chain'])]
    must(all(abs(a - b) < 100 for a, b in zip(away, PLACED)), f'the Direct Draw puts the Chain at {PLACED}, it is {away} away')
