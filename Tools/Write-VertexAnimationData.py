"""Writes the two vertex animations of the tests (docs/design/vertex-animation.md): Tests/Fixtures/VertexAnimation/Flag.lfbk, a
flag that waves in a loop (Vertices), and BreakingBox.lfbk, a box that breaks into 8 pieces (Pieces).

    python Tools/Write-VertexAnimationData.py [--check]

It writes the layout of docs/design/bake.md, section 2.2, on its own, without LIBERA FX: liberafx_vertex_animation_tests reads
the files with Core and compares every vertex with the same formulas. Numbers are rounded to a millionth before they are
stored, so the files are the same on every machine. --check compares the files with new ones and writes nothing.
"""
import argparse
import math
import pathlib
import struct
import sys

TARGET = pathlib.Path(__file__).resolve().parent.parent / "Tests/Fixtures/VertexAnimation"
VERTICES, PIECES = 0, 1


def fraction(value):
    return math.floor(min(max(value, 0.0), 1.0) * 65535 + 0.5)


def octahedral(normal):
    total = sum(abs(lane) for lane in normal)
    x, y, z = (lane / total for lane in normal)
    if z < 0:
        x, y = (1 - abs(y)) * (-1 if x < 0 else 1), (1 - abs(x)) * (-1 if y < 0 else 1)
    return (math.floor(x * 127 + 0.5) + 127) * 256 + math.floor(y * 127 + 0.5) + 127


def rounded(values):
    return tuple(round(value, 6) + 0.0 for value in values)


def stored(movement, columns, frames, rate, loop, points, texels, vertices, indices, pivots=(), piece_of=()):
    """points: everything the box goes around. texels(place): the numbers of all frames; place gives the three fractions."""
    low = [min(point[axis] for point in points) for axis in range(3)]
    size = [max(point[axis] for point in points) - low[axis] for axis in range(3)]

    def place(point):
        return [fraction((point[axis] - low[axis]) / size[axis]) if size[axis] > 0 else 0 for axis in range(3)]

    values = texels(place)
    assert len(values) == columns * frames * 4
    # Version 1, kind 5 (Vertex Animation), 4 numbers a texel, format 2 (16 bit fractions).
    data = b"LFBK" + struct.pack("<8I f 2I", 1, 5, 4, 2, columns, 1, 1, frames, rate, 1 if loop else 0, 0)
    data += struct.pack("<7d", *low, *size, 0) + bytes(32) + struct.pack("<Q", len(values) * 2)
    assert len(data) == 144
    data += struct.pack(f"<{len(values)}H", *values)
    data += struct.pack("<4I", movement, len(vertices), len(indices), len(pivots))
    data += b"".join(struct.pack("<12f", *vertex) for vertex in vertices)
    data += b"".join(struct.pack("<3f", *pivot) for pivot in pivots)
    return data + struct.pack(f"<{len(piece_of)}I", *piece_of) + struct.pack(f"<{len(indices)}I", *indices)


def flag():
    """1.2 m x 0.8 m, held at its left side; a wave runs to the right. 13 x 9 vertices, 24 frames, 24 frames a second."""
    across, up, frames = 13, 9, 24

    def cloth(u, v, frame):
        turn = 2 * math.pi * (1.25 * u - frame / frames) + 0.6 * v
        slope_x = 0.15 * (math.sin(turn) + u * math.cos(turn) * 2.5 * math.pi) / 1.2
        slope_y = 0.15 * u * math.cos(turn) * 0.6 / 0.8
        length = math.sqrt(slope_x ** 2 + slope_y ** 2 + 1)
        return rounded((1.2 * u, 1 + 0.8 * v, 0.15 * u * math.sin(turn))), rounded((-slope_x / length, -slope_y / length, 1 / length))

    spots = [(x / (across - 1), y / (up - 1)) for y in range(up) for x in range(across)]
    vertices = [rounded((1.2 * u, 1 + 0.8 * v, 0)) + (0, 0, 1) + (1, 1, 1, 1) + rounded((u, 1 - v)) for u, v in spots]
    indices = []
    for y in range(up - 1):
        for x in range(across - 1):
            at = y * across + x
            indices += [at, at + 1, at + across + 1, at, at + across + 1, at + across]
    shapes = [cloth(u, v, frame) for frame in range(frames) for u, v in spots]
    points = [vertex[:3] for vertex in vertices] + [position for position, _ in shapes]
    return stored(VERTICES, len(spots), frames, 24, True, points,
                  lambda place: [number for position, normal in shapes for number in place(position) + [octahedral(normal)]], vertices, indices)


def turned(rotation, arm):
    x, y, z, w = rotation
    side = [2 * (y * arm[2] - z * arm[1]), 2 * (z * arm[0] - x * arm[2]), 2 * (x * arm[1] - y * arm[0])]
    last = [y * side[2] - z * side[1], z * side[0] - x * side[2], x * side[1] - y * side[0]]
    return [arm[axis] + side[axis] * w + last[axis] for axis in range(3)]


def breaking_box():
    """A box of 1 m on the ground, in 2 x 2 x 2 pieces that fly off, turn, fall and shrink from frame 20 on. 31 frames, 30 a second."""
    frames, pieces = 31, 8
    pivots, vertices, indices, piece_of = [], [], [], []
    for piece in range(pieces):
        pivot = [(piece >> axis & 1) * 0.5 - 0.25 for axis in range(3)]
        pivot[1] += 0.5
        pivots.append(tuple(pivot))
        for axis in range(3):
            for sign in (1, -1):
                # The two other axes, so that their cross product is the side's normal.
                first, second = ((axis + 1) % 3, (axis + 2) % 3) if sign > 0 else ((axis + 2) % 3, (axis + 1) % 3)
                at = len(vertices)
                for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
                    position, normal = list(pivot), [0, 0, 0]
                    position[axis] += 0.25 * sign
                    position[first] += 0.5 * u - 0.25
                    position[second] += 0.5 * v - 0.25
                    normal[axis] = sign
                    vertices.append((*position, *normal, 1, 1, 1, 1, u, v))
                    piece_of.append(piece)
                indices += [at, at + 1, at + 2, at, at + 2, at + 3]

    def pose(piece, frame):
        seconds, pivot = frame / 30, pivots[piece]
        height = pivot[1] + (2 + 4 * (pivot[1] - 0.5)) * seconds - 4.905 * seconds * seconds
        axis = (pivot[2], 0.25, -pivot[0])
        half = seconds * (2 + piece) / 2
        rotation = [math.sin(half) * lane / math.sqrt(0.1875) for lane in axis] + [math.cos(half)]
        return rounded((pivot[0] * (1 + 4 * seconds), max(height, 0.25), pivot[2] * (1 + 4 * seconds))), min(1, (30 - frame) / 10), rotation

    poses = [pose(piece, frame) for frame in range(frames) for piece in range(pieces)]
    # Between two frames a turning vertex leaves the straight line by at most r (1 - cos(a / 2)); two centimetres are more.
    points = [vertex[:3] for vertex in vertices] + [place for place, _, _ in poses]
    for frame in range(frames):
        for vertex, piece in zip(vertices, piece_of):
            place, size, rotation = poses[frame * pieces + piece]
            arm = turned(rotation, [vertex[axis] - pivots[piece][axis] for axis in range(3)])
            corner = [place[axis] + size * arm[axis] for axis in range(3)]
            points += [rounded(lane - 0.02 for lane in corner), rounded(lane + 0.02 for lane in corner)]

    def texels(place):
        return [number for spot, size, rotation in poses
                for number in place(spot) + [fraction(size)] + [fraction(round(lane, 6) * 0.5 + 0.5) for lane in rotation]]

    return stored(PIECES, pieces * 2, frames, 30, False, points, texels, vertices, indices, pivots, piece_of)


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-VertexAnimationData.py", "Tests/Fixtures/VertexAnimation/**"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="compare the files, write nothing")
    check = parser.parse_args().check
    stale = []
    for name, data in (("Flag.lfbk", flag()), ("BreakingBox.lfbk", breaking_box())):
        path = TARGET / name
        if check:
            if not path.is_file() or path.read_bytes() != data:
                stale.append(name)
            continue
        TARGET.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        print(f"{path}: {len(data)} bytes")
    if stale:
        print("Not the files of this script: " + ", ".join(stale) + ". Run python Tools/Write-VertexAnimationData.py")
    return 1 if stale else 0


if __name__ == "__main__":
    sys.exit(main())
