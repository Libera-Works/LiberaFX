"""Models that face a camera of the graph, and one with a Transform in the order Rotation, Scale, Translation, stand as the compiler expects (docs/design/matrix-values.md).

The camera of the graph circles around them. A box has the size (1.2, 0.25, 0.5) m and turns about every axis, a second one only about the world's up.
Where the corners of all boxes are is what the compiler wrote; from two sides the picture has to be the outline of these boxes, and nothing else."""
import json

from liberatools.engine_tests import LIMITED, Picture, Record, Scene, View, must

TIMES = {'0 s': 0, '0.5 s': 30, '2 s': 90}
FRONT, SIDE = ((6, -1, -40), (0, 1, 0), (0, 0, 1)), ((6, 40, 1), (0, 0, 1), (0, -1, 0))


def seen(eye: tuple, up: tuple, along: tuple) -> View:
    return View(24, eye, tuple(a + 40 * b for a, b in zip(eye, along)), up, size=720, sun=along)


def side(name: str, along: tuple) -> Scene:
    scene = Scene('billboard/moving-camera.lfxp', meshes={'/Engine/BasicShapes/Cube.Cube': 'cube'}, view=seen(*along), also=LIMITED).fact('poses', 'billboard/moving-camera.expected.json')
    for when, frames in TIMES.items():
        scene.step(frames or 1, seconds=1 / 60 if frames else 0, rendered=True).picture(when)
    return scene


SCENES = {'front': side('front', FRONT), 'above': side('above', SIDE)}


def outline(picture: Picture, node: dict) -> set[tuple[int, int]]:
    """The pixels of a box, those within the hull of its corners."""
    x, z, size, middle = node['forward'], node['up'], node['scale'], node['position']
    y = z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]
    corners = sorted({picture.where(tuple(m + a * size[0] * p / 2 + b * size[1] * q / 2 + c * size[2] * r / 2 for m, p, q, r in zip(middle, x, y, z))) for a in (-1, 1) for b in (-1, 1) for c in (-1, 1)})

    def half(points: list) -> list:
        line = []
        for point in points:
            while len(line) > 1 and (line[-1][0] - line[-2][0]) * (point[1] - line[-2][1]) <= (line[-1][1] - line[-2][1]) * (point[0] - line[-2][0]):
                line.pop()
            line.append(point)
        return line[:-1]
    hull = half(corners) + half(corners[::-1])
    edges = list(zip(hull, hull[1:] + hull[:1]))
    return {(u, v) for v in range(int(min(p[1] for p in hull)), int(max(p[1] for p in hull)) + 1) for u in range(int(hull[0][0]), int(max(p[0] for p in hull)) + 1)
            if all((b[0] - a[0]) * (v + .5 - a[1]) >= (b[1] - a[1]) * (u + .5 - a[0]) for a, b in edges)}


def check(records: dict[str, Record]) -> None:
    wrong = []
    for name, record in records.items():
        for when, frame in zip(TIMES, json.loads(record.facts['poses'])['frames']):
            picture, bright = record.pictures[when], record.pictures[when].bright()
            drawn = {(at % picture.size, at // picture.size) for at, value in enumerate(bright) if value > .02}
            boxes = [outline(picture, node) for node in frame['nodes']]
            for number, box in enumerate(boxes):
                inside = {(u, v) for u, v in box if {(u - 1, v), (u + 1, v), (u, v - 1), (u, v + 1)} <= box}
                if not inside or inside - drawn:
                    wrong.append(f'{name}, {when}: {len(inside & drawn)} of the {len(inside)} pixels inside box {number} are drawn')
            near = {(u + a, v + b) for u, v in set().union(*boxes) for a in (-1, 0, 1) for b in (-1, 0, 1)}
            if len(drawn - near) > 20:
                wrong.append(f'{name}, {when}: {len(drawn - near)} pixels are drawn beside the boxes')
    must(not wrong, '; '.join(wrong))
