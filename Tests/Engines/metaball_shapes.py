"""Metaballs that are boxes, capsules and rings have the same faces in every engine, as CPU particles, GPU particles and a Direct Draw (#489, docs/design/metaball-shapes.md).

cpu-shapes and gpu-shapes: a box, a capsule and a ring, turned, each alone. cpu-melt and gpu-melt: two boxes that are one body, though there is a gap between their
faces. direct-shapes: one ring. What must be seen is calculated here from the field of the design page; Tests/MetaballShapeTests.cs makes the fixtures with the same numbers."""
import math

from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

ISO = .5
CORE = math.sqrt(1 - ISO ** (1 / 3))
VIEW = View(4.6, (0, .1, -10), (0, .1, 0), (0, 1, 0), size=240)
ROWS = {  # kind, place along X, size; Melt Width
    'shapes': ([('box', -1.3, (.8, 1.1, .8)), ('capsule', 0, (.8, 1.1, .8)), ('ring', 1.3, (.8, 1.1, .8))], .1),
    'melt': ([('box', -.4, (.6, .6, .6)), ('box', .4, (.6, .6, .6))], .5),
    'direct': ([('ring', 0, (1.6, .3, 1.6))], .1)}
SCENES = {name: Scene(f'metaball/{name}.lfxp', view=VIEW, also=() if name.startswith('gpu') else LIMITED)
          .step(75, rendered=True).picture('playing').stop().step(6, rendered=True).picture('stopped')
          for name in ('cpu-shapes', 'gpu-shapes', 'cpu-melt', 'gpu-melt', 'direct-shapes')}
(SX, CX), (SZ, CZ) = ((math.sin(math.radians(angle)), math.cos(math.radians(angle))) for angle in (50, 20))
AXES = ((CZ, SZ, 0), (-SZ * CX, CZ * CX, SX), (SZ * SX, -CZ * SX, CX))


def distance(kind: str, size: tuple, p: tuple) -> float:
    x, y, z = (sum(a * b for a, b in zip(p, axis)) for axis in AXES)
    if kind == 'box':
        q = [abs(a) - b / 2 for a, b in zip((x, y, z), size)]
        return math.hypot(*(max(a, 0) for a in q)) + min(max(q), 0)
    if kind == 'capsule':
        r = min(size[0], size[1]) / 2
        half = size[1] / 2 - r
        return math.hypot(x, y - min(max(y, -half), half), z) - r
    tube = min(size[1] / 2, size[0] / 6)
    return math.hypot(math.hypot(x, z) - (size[0] / 2 - tube), y) - tube


def highest(row: list, melt: float, x: float, y: float) -> float:
    """The most of the field along the way of the light to a pixel."""
    most = 0
    for step in range(-45, 46):
        field = 0
        for kind, along, size in row:
            if abs(x - along) < 1.5:
                u = max(0, CORE + (1 - CORE) * distance(kind, size, (x - along, y, step * .02)) / melt)
                field += max(0, 1 - u * u) ** 3
        most = max(most, field)
    return most


def compare(name: str, picture: Picture, row: list, melt: float) -> None:
    """Every fourth pixel each way, but not those within a cell of the grid of an edge."""
    metre = picture.size / VIEW.metres
    inside = {(x, y): highest(row, melt, (x + .5 - picture.size / 2) / metre, (picture.size / 2 - y - .5) / metre) >= ISO
              for y in range(0, picture.size, 4) for x in range(0, picture.size, 4)}
    sure = [at for at, seen in inside.items() if all(inside.get((at[0] + a, at[1] + b), seen) == seen for a in (-4, 0, 4) for b in (-4, 0, 4))]
    right = picture.right[0]   # the picture may have X to the left
    wrong = [at for at in sure if (max(picture.pixel(at[0] if right > 0 else picture.size - 1 - at[0], at[1])) > .04) != inside[at]]
    drawn = sum(inside[at] for at in sure)
    must(drawn > 30, f'{name}: {drawn} pixels to look at')
    must(len(wrong) <= 2, f'{name}: {len(wrong)} of {len(sure)} pixels are not as the field says, {[(at, "missing" if inside[at] else "too much") for at in wrong[:6]]}')


def check(records: dict[str, Record]) -> None:
    for name, record in records.items():
        row, melt = ROWS['direct' if name.startswith('direct') else name.split('-')[1]]
        compare(name, record.pictures['playing'], row, melt)
        if name.endswith('melt'):
            must(max(record.pictures['playing'].at((0, .1, 0))) > .04, f'{name}: the two boxes are one body')
        stopped = record.pictures['stopped']
        rest = sum(max(stopped.pixel(x, y)) > .04 for y in range(stopped.size) for x in range(stopped.size))
        must(rest == 0, f'{name}: after Stop {rest} pixels are still there')
    for shape in ('shapes', 'melt'):   # the same surface from CPU and from GPU particles
        if f'cpu-{shape}' in records and f'gpu-{shape}' in records:
            cpu, gpu = (records[f'{kind}-{shape}'].pictures['playing'] for kind in ('cpu', 'gpu'))
            other = sum(max(abs(a - b) for a, b in zip(cpu.pixel(x, y), gpu.pixel(x, y))) > .12 for y in range(cpu.size) for x in range(cpu.size))
            must(other < 150, f'{shape}: {other} pixels of the CPU particles are not as those of the GPU particles')
