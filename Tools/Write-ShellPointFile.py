"""Writes the PLY of the sample CpuPointFile: a shell that winds around itself, as a cloud of points with normals and colours.

The file is made here and holds nothing from anywhere else. Z is up and the shell looks along -Y, as in most tools that write PLY.
Usage: python Tools/Write-ShellPointFile.py [--check]
"""

import argparse
import math
import struct
import sys
from pathlib import Path

TARGET = Path(__file__).resolve().parent.parent / "Editor" / "Assets" / "Samples" / "Shell.ply"
POINTS = 2400
TURNS = 2.6
GROWTH = 0.17  # of the radius, for each radian
HEIGHT = 2.0  # metres


def screen(colour: tuple[float, float, float]) -> bytes:
    return bytes(max(0, min(255, round(value * 255))) for value in colour)


def shell() -> list[tuple[tuple[float, ...], tuple[float, ...], bytes]]:
    last = TURNS * 2 * math.pi
    golden = (math.sqrt(5) - 1) / 2
    rows = []
    for index in range(POINTS):
        # Evenly over the area, which grows with the square of the radius; the angle around the tube by the golden ratio.
        share = (index + 0.5) / POINTS
        low = math.exp(-2 * GROWTH * last)
        turn = last + math.log(low + share * (1 - low)) / (2 * GROWTH)
        around = 2 * math.pi * ((index * golden) % 1)
        radius = math.exp(GROWTH * (turn - last))
        tube = 0.46 * radius
        out = (math.cos(turn), math.sin(turn))
        normal = (out[0] * math.cos(around), -math.sin(around), out[1] * math.cos(around))
        place = (out[0] * radius + normal[0] * tube, normal[1] * tube * 0.8, out[1] * radius + normal[2] * tube)
        # Brown stripes on the outer side of a cream shell.
        stripe = max(0.0, math.cos(around)) * (0.5 + 0.5 * math.cos(turn * 9)) ** 2
        cream, brown = (0.96, 0.88, 0.74), (0.72, 0.30, 0.12)
        rows.append((place, normal, screen(tuple(a + (b - a) * stripe for a, b in zip(cream, brown)))))
    bottom = min(place[2] for place, _, _ in rows)
    top = max(place[2] for place, _, _ in rows)
    middle = (min(place[0] for place, _, _ in rows) + max(place[0] for place, _, _ in rows)) / 2
    scale = HEIGHT / (top - bottom)
    return [(((x - middle) * scale, y * scale, (z - bottom) * scale), normal, colour) for (x, y, z), normal, colour in rows]


def ply() -> bytes:
    rows = shell()
    header = ["ply", "format binary_little_endian 1.0", "comment Made by Tools/Write-ShellPointFile.py of LIBERA FX", f"element vertex {len(rows)}"]
    header += [f"property float {name}" for name in ("x", "y", "z", "nx", "ny", "nz")]
    header += [f"property uchar {name}" for name in ("red", "green", "blue")]
    header.append("end_header")
    body = b"".join(struct.pack("<6f", *place, *normal) + colour for place, normal, colour in rows)
    return ("\n".join(header) + "\n").encode("ascii") + body


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-ShellPointFile.py", "Editor/Assets/Samples/Shell.ply"]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="say whether the file is the one this script makes")
    options = parser.parse_args()
    data = ply()
    if options.check:
        same = TARGET.is_file() and TARGET.read_bytes() == data
        print(f"{TARGET.name} is {'as this script makes it' if same else 'different from what this script makes'}.")
        return 0 if same else 1
    TARGET.write_bytes(data)
    print(f"{TARGET}: {POINTS} points, {len(data)} bytes.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
