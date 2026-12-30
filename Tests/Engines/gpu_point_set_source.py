"""GPU particles publish their places, and the line that joins them, as Point Sets for the GPU and the CPU (#109, #228, docs/design/point-set-gpu-sources.md).

16 particles of Swarm stand in a row. Particle i of Copy, on the GPU too, stands a metre before point i. Echo is born on the points on the CPU,
so they come back from the graphics card, again and again; nobody on the CPU reads the lines, so they never do. What the GPU has written is
what Core makes of the same particles, word for word."""
from liberatools.engine_tests import Record, Scene, distance, must

COUNT = 16
SCENES = {'row': Scene('point-set/gpu-point-set-source.lfxp', manual_root=True, names='point-set/gpu-point-set-source.nodes.txt',
                       gpu={'Swarm': 64, 'Copy': COUNT}, cpu=('Echo',), published=('Swarm',)).step(60, rendered=True).read('end')}
APART = None   # how often the points have come back to the CPU, and so how many of Echo are born, is up to the engine


def check(records: dict[str, Record]) -> None:
    read = records['row']['end']
    points, lines = sorted(read.published['Swarm'], key=lambda item: item.joined)
    must(not points.joined and lines.joined, 'Swarm publishes its points and its line')
    for item in (points, lines):
        must(len(item.points) == COUNT, f'{len(item.points)} points, not {COUNT}')
        for index, (place, *_) in enumerate(item.points):
            must(distance(place, (.25 * index - 2, 1, 0)) < 1e-4, f'point {index} is where particle {index} is: {place}')
    must(lines.lines == COUNT - 1 and abs(lines.length - .25 * (COUNT - 1)) < 1e-4, f'one strip: {lines.lines} lines, {lines.length} m')
    copies = read.gpu['Copy']
    for index, (place, *_) in enumerate(points.points):
        must(index + 1 in copies and distance(copies[index + 1].position, (place[0], place[1], place[2] + 1)) < 1e-4, f'Copy {index} stands before point {index}: {copies.get(index + 1)}')
    must(points.handed_over >= 2, f'the points come back to the CPU again and again: {points.handed_over} times')
    must(lines.queued == 0 and lines.handed_over == 0, f'the lines never do: asked for {lines.queued} times')
    must(len(read.cpu['Echo']) > 0, 'Echo is born on the points')
