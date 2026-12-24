"""Writes the blue noise that the Noise card bundles: Editor/Assets/Textures/BlueNoise.pgm (docs/design/procedural-textures-2.md, section 3).

    python Tools/Write-BlueNoise.py [--check]

Each of the 64 x 64 pixels has its own rank, 0 to 4095. The pixels below any rank are spread evenly and without clumps,
also over the edges, so the picture tiles. The ranks come from the void-and-cluster method (R. Ulichney, 1993) with a
Gaussian of 1.5 pixels. The start is a fixed row of numbers, so the file is the same on every machine.
--check compares the file with a new one and writes nothing.
"""
import argparse
import math
import pathlib
import sys

SIDE = 64
COUNT = SIDE * SIDE
TARGET = pathlib.Path(__file__).resolve().parent.parent / "Editor/Assets/Textures/BlueNoise.pgm"


def ranks():
    # Whole numbers, so that adding and taking away leaves no rest and no machine rounds differently.
    reach = 9
    weight = [(dy * SIDE, dx, round(math.exp(-(dx * dx + dy * dy) / (2 * 1.5 * 1.5)) * (1 << 40)))
              for dy in range(-reach, reach + 1) for dx in range(-reach, reach + 1)]
    energy, on = [0] * COUNT, [False] * COUNT

    def put(at, sign):
        on[at] = sign > 0
        row, column = at - at % SIDE, at % SIDE
        for down, across, value in weight:
            energy[(row + down) % COUNT + (column + across) % SIDE] += sign * value

    def cluster():
        return max((at for at in range(COUNT) if on[at]), key=lambda at: (energy[at], -at))

    def void():
        return min((at for at in range(COUNT) if not on[at]), key=lambda at: (energy[at], at))

    state = 1
    while sum(on) < COUNT // 10:
        state = (state * 1103515245 + 12345) % (1 << 31)
        if not on[(state >> 8) % COUNT]:
            put((state >> 8) % COUNT, 1)
    while True:  # even out the start
        fullest = cluster()
        put(fullest, -1)
        emptiest = void()
        put(emptiest, 1)
        if emptiest == fullest:
            break
    start = [at for at in range(COUNT) if on[at]]
    rank = [0] * COUNT
    for value in reversed(range(len(start))):
        at = cluster()
        put(at, -1)
        rank[at] = value
    for at in start:
        put(at, 1)
    for value in range(len(start), COUNT):
        at = void()
        put(at, 1)
        rank[at] = value
    return rank


def reads() -> list[str]:
    """What --check reads, as globs of Tools/test-impact.json: the suite generated-code runs for a change to any of it."""
    return ["Tools/Write-BlueNoise.py", "Editor/Assets/Textures/BlueNoise.pgm"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true")
    arguments = parser.parse_args()
    data = f"P5\n{SIDE} {SIDE}\n{COUNT - 1}\n".encode() + b"".join(rank.to_bytes(2, "big") for rank in ranks())
    if arguments.check:
        if not TARGET.is_file() or TARGET.read_bytes() != data:
            print(f"{TARGET} is not what this script writes")
            return 1
        return 0
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    TARGET.write_bytes(data)
    print(f"wrote {TARGET}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
