"""What happens in the movements at which moment, and the scene of the samples (#449, #287). Every engine reads it from the extras of Humanoid.glb.

In the extras of a clip, all in the space of the figure as the file has it (Y up, the front is +Z, metres and seconds):
  trail: ranges in which the blade cuts, where the samples draw its trail, worked out from the speed of the tip;
  landings: when a foot comes down, which one, the place on the ground, and how big its dust is.
In the extras of the scene:
  blade: the bone in the hand and the bone at the tip; the blade lies between them;
  show: the scene that every engine plays: the clips, the way of the figure along Z, and the camera.
"""
# A cut goes from the hit in both directions while the tip is faster than this part of the fastest moment of the cut.
CUT = 0.15
LAST = 1 / 30  # seconds after it: also a game with 30 frames a second then has one more frame, in which the trail is gone
# Seconds, foot, size of the dust. In Walk the heels, in the sword movements the beginning of a stand after a big step (PLANTS in transfer.py).
LANDINGS = {
    "Walk": ((0.0, "l", 0.7), (32 / 60, "r", 0.7)),
    "SwordSwing": ((5 / 30, "r", 1.0), (26 / 30, "l", 0.8)),
    "SwordCombo": ((5 / 30, "r", 1.0), (47 / 30, "l", 1.6)),
}
BLADE = {"bone": "weapon_r", "tip": "weapon_tip_r"}
# Two walks of 1.125 m/s, a short stand, and the combo, whose last pose stays. A clip goes over into the next where their times overlap.
WALK = 64 / 30  # two rounds of the clip
SHOW = {
    "length": round(WALK + 4.4, 4),
    "clips": [{"clip": "Walk", "from": 0.0, "to": round(WALK + 0.25, 4)}, {"clip": "Idle", "from": round(WALK, 4), "to": round(WALK + 0.8, 4)},
              {"clip": "SwordCombo", "from": round(WALK + 0.7, 4), "to": round(WALK + 4.4, 4)}],
    "way": [{"time": round(time, 4), "z": z} for time, z in ((0.0, -2.4), (WALK, 0.0), (WALK + 0.125, 0.105), (WALK + 0.25, 0.14), (WALK + 4.4, 0.14))],
    "camera": {"eye": [6.2, 1.8, 3.4], "at": [0.0, 1.0, 1.7], "fov": 28.0},
}
SOLE = 0.012  # metres above the lowest point: what touches the ground


def landings(title, movement, sole_points):
    """The landings of a clip with their places: the middle of what touches the ground. sole_points(frame, end) gives the points of a sole, Z up."""
    result = []
    for time, end, size in LANDINGS.get(title, ()):
        points = sole_points(movement[round(time * 60)], "_" + end)
        low = min(point.z for point in points)
        if low > 0.004:
            raise SystemExit(f"{title}: the foot '{end}' is {low * 1000:.0f} mm above the ground at {time:.3f} s, where it lands")
        down = [point for point in points if point.z < low + SOLE]
        middle = [(min(point[axis] for point in down) + max(point[axis] for point in down)) / 2 for axis in (0, 1)]
        result.append({"time": round(time, 4), "foot": end, "place": [round(middle[0], 3), 0.0, round(-middle[1], 3)], "size": size})
    return result


def trails(tips, hits, rate):
    """The ranges of the cuts, from the places of the tip in all frames and the moments of the hits."""
    speed = [0.0] + [(after - before).length * rate for before, after in zip(tips, tips[1:])]  # on the way to each frame
    result = []
    for hit in hits:
        near = range(max(1, round((hit - 0.1) * rate)), round((hit + 0.1) * rate) + 1)
        top = max(near, key=lambda frame: speed[frame])
        slow = speed[top] * CUT
        begin, end = top, top
        while begin > 1 and speed[begin - 1] >= slow:
            begin -= 1
        while end + 1 < len(speed) and speed[end] >= slow:
            end += 1
        result.append({"from": round((begin - 1) / rate, 4), "to": round(end / rate + LAST, 4)})
    return result


def notes(title, movement, sole_points, tips, hits, rate):
    found = {}
    if hits:
        found["trail"] = trails(tips, hits, rate)
    if title in LANDINGS:
        found["landings"] = landings(title, movement, sole_points)
    return found
