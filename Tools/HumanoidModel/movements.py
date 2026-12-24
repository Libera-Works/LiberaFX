"""The figure's quiet movements (#449): Idle, Walk and Cast. What the body does at which moment; the rig makes the turn of each bone from it.

A key holds what is known at that moment; what it leaves out goes on between the keys before and after. Metres and degrees, all in the world:
  hips: place against rest; pelvis, chest: turned to the left, leaned to the front, leaned to the left; look: the head;
  shrug: the shoulder up and forwards; foot: x, y of the ankle, turned to the left, toes up, height;
  arm_r: wrist, where the elbow points, blade, edge; arm_l: wrist, elbow, fingers, palm.
A thing with a 'lead' comes earlier than its keys, one with a 'lag' later: the hips begin, the hand is last. transfer.py has the blows.
"""
import math

from mathutils import Quaternion, Vector

from HumanoidModel.figure import UP
from HumanoidModel.rig import GRIP, LOOSE, OPEN, Curve, turn

RATE = 60
STRIDE, WALK_FRAMES = 1.2, 64  # metres and frames of a whole cycle, two steps
WALK_SPEED = STRIDE * RATE / WALK_FRAMES  # 1.125 m/s

STAND_L, STAND_R = (0.125, -0.10, 6, 0, 0), (-0.135, 0.13, -28, 0, 0)
STAND = {
    "hips": (0, 0.0, -0.026), "pelvis": (-14, 2, 0), "chest": (-8, 4, 0), "look": (0, 2, 0), "shrug_l": (0, 0), "shrug_r": (0, 0), "foot_l": STAND_L, "foot_r": STAND_R,
    "arm_r": ((-0.355, -0.10, 0.965), (-0.5, 0.9, 0), (-0.20, -0.86, -0.46), (0, 0.4, -0.9)),
    "arm_l": ((0.325, -0.115, 0.965), (0.6, 0.8, 0), (0.08, -0.32, -0.94), (-0.92, 0.25, -0.1)),
    "grip_l": LOOSE,
}


def on_ball(foot, yaw, tilt):
    """The foot with its heel up, turned on its ball, which stays where it is."""
    x, y, before = foot[:3]
    ball = Vector((0, -0.138, 0))
    moved = Vector((x, y, 0)) + turn("Z", before) @ ball - turn("Z", yaw) @ ball
    return moved.x, moved.y, yaw, tilt, 0


def feet(name, *keys):
    return [(time, {"foot" + name: foot}) for time, foot in keys]


def idle():
    arm_r, arm_l = STAND["arm_r"], STAND["arm_l"]
    # One breath, and one slow shift of the weight; each part has its own moment, so the body never stands still as a whole.
    return {"seconds": 4.0, "loop": True, "keys": [(0.0, STAND),
        (0.90, {"hips": (-0.032, 0.006, -0.036), "pelvis": (-16.5, 2, -2.6), "look": (2.5, 1, -0.6)}),
        (1.30, {"chest": (-6.5, -0.5, 1.6), "shrug_l": (5, -3), "shrug_r": (5, -3)}),
        (1.50, {"arm_r": ((-0.372, -0.090, 0.985), arm_r[1], (-0.24, -0.86, -0.42), arm_r[3]), "arm_l": ((0.332, -0.105, 0.983), arm_l[1], (0.13, -0.30, -0.94), arm_l[3])}),
        (2.00, {"hips": (0.002, -0.001, -0.022), "look": (0.5, 0, 0)}),
        (2.95, {"hips": (0.030, -0.007, -0.034), "pelvis": (-11.5, 2.4, 2.4), "look": (-2.5, 2, 0.6)}),
        (3.10, {"chest": (-9.5, 6.2, -1.4), "shrug_l": (-0.8, 0.8), "shrug_r": (-0.8, 0.8)}),
        (3.30, {"arm_r": ((-0.350, -0.108, 0.958), arm_r[1], (-0.18, -0.86, -0.49), arm_r[3]), "arm_l": ((0.334, -0.128, 0.958), arm_l[1], (0.06, -0.36, -0.93), arm_l[3])})]}


def cast():
    """The left hand gathers above the head, holds, and throws forwards. The release is at 1.47 s."""
    back, ahead = (0.6, 0.6, -0.5), (0.75, 0.15, -0.6)
    low = STAND["arm_r"]
    keys = [(0.0, STAND),
        (0.24, {"hips": (0.008, 0.010, -0.115), "pelvis": (-8, 9, 1), "chest": (-14, 22, 2), "look": (0, 12, 0), "shrug_l": (-2, 8), "arm_l": ((0.20, -0.36, 0.92), (0.8, 0.6, -0.1), (-0.25, -0.75, -0.45), (-0.6, 0.1, 0.7))}),
        (0.46, {"arm_l": ((0.36, -0.42, 1.38), (0.8, 0.5, -0.4), (0.25, -0.65, 0.65), (-0.1, 0.6, 0.75)), "grip_l": LOOSE}),
        (0.70, {"hips": (-0.020, 0.030, -0.018), "pelvis": (-2, -5, -2), "chest": (10, -14, -6), "look": (6, -20, 0), "shrug_l": (18, 0), "shrug_r": (0, -5),
            "arm_l": ((0.26, -0.04, 1.90), (0.8, 0.1, -0.5), (0.25, 0.80, 0.45), (-0.10, -0.35, 0.93)), "grip_l": OPEN, "arm_r": ((-0.46, 0.08, 1.04), low[1], (-0.55, -0.66, -0.50), low[3])}),
        # Held under the load on the hand.
        (0.92, {"hips": (-0.024, 0.042, -0.048), "chest": (12, -12, -7), "arm_l": ((0.26, -0.02, 1.86), (0.8, 0.1, -0.5), (0.25, 0.82, 0.38), (-0.10, -0.30, 0.95))}),
        (1.12, {"hips": (-0.022, 0.038, -0.040), "pelvis": (0, -5, -2), "chest": (12, -14, -6), "look": (6, -18, 0), "arm_l": ((0.26, -0.02, 1.86), (0.8, 0.1, -0.5), (0.25, 0.82, 0.42), (-0.10, -0.32, 0.94))}),
        # Drawn back like a stone to throw, and held for a moment.
        (1.27, {"hips": (-0.045, 0.125, -0.125), "pelvis": (20, -10, -4), "chest": (52, -18, -8), "look": (4, 0, 0), "shrug_l": (10, -14), "arm_l": ((0.36, 0.40, 1.60), back, (0.10, 0.45, 0.88), (-0.05, -0.85, 0.4)), "grip_l": OPEN,
            "arm_r": ((-0.28, -0.40, 1.17), (-0.7, 0.3, -0.6), (-0.45, -0.80, -0.15), (0, 0.2, -0.95))}),
        (1.37, {"hips": (-0.046, 0.135, -0.140), "pelvis": (22, -11, -4), "chest": (57, -19, -9), "arm_l": ((0.37, 0.43, 1.58), back, (0.10, 0.48, 0.86), (-0.05, -0.85, 0.4))}),
        (1.43, {"hips": (0.0, -0.08, -0.155), "pelvis": (-4, 4, 0), "chest": (20, -2, -2), "arm_l": ((0.42, -0.05, 1.58), back, (0.08, 0.25, 0.96), (-0.05, -0.95, 0.2))}),
        (1.48, {"hips": (0.030, -0.215, -0.170), "pelvis": (-24, 14, 3), "chest": (-34, 20, 4), "look": (0, 4, 0), "shrug_l": (4, 20), "arm_l": ((0.09, -0.96, 1.35), ahead, (0.03, -0.30, 0.95), (-0.02, -0.96, -0.2)),
            "arm_r": ((-0.38, 0.14, 1.09), low[1], (-0.70, -0.30, -0.60), low[3])}),
        (1.58, {"hips": (0.038, -0.250, -0.188), "pelvis": (-32, 17, 4), "chest": (-52, 24, 6), "shrug_l": (4, 26), "arm_l": ((0.03, -1.05, 1.31), ahead, (0.02, 0.08, 0.99), (-0.02, -0.99, 0.05)),
            "arm_r": ((-0.27, 0.16, 1.13), low[1], (-0.78, 0.05, -0.60), low[3])}),
        (1.82, {"hips": (0.036, -0.235, -0.175), "pelvis": (-30, 15, 4), "chest": (-47, 21, 5), "arm_l": ((0.04, -1.01, 1.31), ahead, (0.03, -0.08, 0.99), (-0.02, -0.99, -0.05)), "grip_l": OPEN,
            "arm_r": ((-0.30, 0.16, 1.11), low[1], (-0.76, 0.0, -0.62), low[3])}),
        (2.14, {"hips": (0.004, -0.040, -0.070), "pelvis": (-18, 5, 0), "chest": (-20, 9, 1), "look": (0, 3, 0), "arm_l": ((0.27, -0.50, 1.12), (0.8, 0.5, -0.4), (0.10, -0.75, -0.50), (-0.6, 0.2, -0.6)), "shrug_l": (0, 5)}),
        (2.36, {"hips": (-0.004, 0.006, -0.032), "pelvis": (-14, 2, 0), "chest": (-8, 3.5, 0), "arm_l": ((0.33, -0.15, 0.97), (0.6, 0.8, 0), (0.10, -0.40, -0.92), (-0.92, 0.25, -0.1)), "grip_l": LOOSE, "shrug_r": (0, 0),
            "arm_r": ((-0.36, -0.07, 0.967), low[1], (-0.22, -0.85, -0.47), low[3])}),
        (2.6, STAND)]
    forward = (0.140, -0.42, 5)
    keys += feet("_l", (1.24, STAND_L), (1.34, (0.13, -0.13, 6, -4, 0.050)), (1.42, (0.138, -0.33, 5, 12, 0.045)), (1.475, (*forward, 10, 0)), (1.51, (*forward, 0, 0)), (1.90, (*forward, 0, 0)),
        (1.97, (0.14, -0.385, 5, -12, 0.016)), (2.07, (0.13, -0.20, 5, 0, 0.036)), (2.17, STAND_L))
    keys += feet("_r", (1.38, STAND_R), (1.50, on_ball(STAND_R, -24, -28)), (1.60, on_ball(STAND_R, -22, -38)), (1.88, on_ball(STAND_R, -22, -36)), (2.18, STAND_R))
    return {"seconds": 2.6, "keys": keys, "lead": {"pelvis": 0.016, "chest": 0.006}, "lag": {"lower": 0.006, "hand": 0.014}}


STANCE = 0.62  # of a cycle a foot is on the ground
TILTS = Curve([(0.0, (19,)), (0.085, (0,)), (0.33, (0,)), (0.46, (-13,)), (STANCE, (-52,)), (0.70, (-46,)), (0.83, (-12,)), (0.94, (19,))], loop=1.0)


def walking_foot(phase, side):
    """A foot in the walk, from the touch of its heel: with the ground while it stands, then swung forward, leaving and meeting the ground at its speed."""
    phase %= 1.0
    start = -0.275 * STRIDE
    if phase < STANCE:
        y, lift = start + STRIDE * phase, 0.0
    else:
        t = (phase - STANCE) / (1 - STANCE)
        y0, y1, speed = start + STRIDE * STANCE, start, STRIDE * (1 - STANCE)
        y = y0 * (2 * t**3 - 3 * t**2 + 1) + y1 * (3 * t**2 - 2 * t**3) + speed * (t**3 - 2 * t**2 + t) + speed * (t**3 - t**2)
        lift = 0.050 * math.sin(math.pi * t ** 0.8) ** 1.1
    return 0.082 * side, y, 5 * side, TILTS.at(phase)[0], lift


def walk(phase):
    """The state at a part of the cycle; at 0 the left heel touches the ground."""
    wave = lambda shift, times=1: math.cos(2 * math.pi * times * (phase - shift))
    state = {
        # Low when both feet are down, high over the standing leg; to the left over the left leg.
        "hips": (0.020 * wave(0.30), -0.004 * wave(0.12, 2), -0.043 - 0.020 * wave(0.035, 2)),
        # The hip goes forward with its leg (the left one at 0), and sinks on the side of the leg that swings.
        "turn": (-7.5 * wave(0.0), 4, 3.2 * wave(0.22)),
        "bend": (13.5 * wave(0.02), 1.5 + 1.0 * wave(0.12, 2), -4.2 * wave(0.24)),
        "look": (1.2 * wave(0.05), 3 + 0.8 * wave(0.15, 2), 0.4 * wave(0.25)),
        "shrug_l": (0, -4 * wave(0.03)), "shrug_r": (0, 3 * wave(0.03)),
        "foot_l": walking_foot(phase, 1), "foot_r": walking_foot(phase + 0.5, -1), "grip_l": LOOSE,
    }
    return state


def walking_arm(figure, end, side, phase, turned, place):
    wave = lambda shift: math.cos(2 * math.pi * (phase - shift))
    # The left arm is back when the left leg is in front. The right one carries the sword and swings less.
    reach, middle, open_out, flex = (24, 3, 9, 20) if side > 0 else (13, 2, 15, 24)
    ahead = middle - side * reach * wave(0.03)
    bend = flex - side * (11 if side > 0 else 5) * wave(0.09)
    upper = turn("X", -ahead) @ turn("Y", -open_out * side) @ -UP
    lower = turn("X", -ahead - bend) @ turn("Y", -open_out * 0.55 * side) @ -UP
    goal = place["upper_arm" + end] + upper * 0.285 + lower * 0.255
    if side > 0:
        late = turn("X", -ahead - bend + 7 * wave(0.17)) @ turn("Y", -4)
        first, second = late @ -UP, late @ Vector((-0.95, 0.3, 0))
    else:
        dip = turn("Z", 2.5 * wave(0.1)) @ turn("X", -3.5 * wave(0.12))
        first, second = dip @ Vector((-0.17, -0.82, -0.56)), dip @ Vector((0, 0.56, -0.82))
    figure.arm(end, side, goal, Vector((0.35 * side, 1, 0)), first, second, turned, place, "arm" + end)

MOVEMENTS = {"Idle": idle, "Cast": cast}


def walk_frames(figure):
    result = []
    for number in range(WALK_FRAMES + 1):
        phase = number % WALK_FRAMES / WALK_FRAMES
        state = walk(phase)
        turned, place = figure.trunk(state)
        for side, end in ((1, "_l"), (-1, "_r")):
            figure.leg(end, side, state["foot" + end], turned, place, "leg" + end)
            walking_arm(figure, end, side, phase, turned, place)
        finish(figure, state, turned)
        result.append((turned, place["hips"]))
    return result


def frames(figure, name):
    """For each key of a movement the turn of every bone and the place of the hips."""
    figure.stretch = {}
    if name == "Walk":
        return walk_frames(figure)
    plan = MOVEMENTS[name]()
    seconds, loop = plan["seconds"], plan.get("loop", False)
    lead, lag, period = plan.get("lead", {}), plan.get("lag", {}), plan["seconds"] if loop else 0
    found = {}
    for time, key in plan["keys"]:
        for what, value in key.items():
            found.setdefault(what, []).append((time, value))
    curves = {what: Curve(keys, period, flowing=True) for what, keys in found.items() if not what.startswith("arm")}
    # A hand is placed in the world at its keys only. Between them the joints turn, so that the hand goes in arcs.
    joints = {}
    for end, side in (("_l", 1), ("_r", -1)):
        parts = {"upper": [], "lower": [], "hand": []}
        for time, (goal, pole, first, second) in sorted(found["arm" + end], key=lambda key: key[0]):
            turned, place = figure.trunk({what: curve.at(time) for what, curve in curves.items()})
            figure.arm(end, side, Vector(goal), Vector(pole), Vector(first), Vector(second), turned, place, f"arm{end} at {time:.2f}")
            chain = [turned[bone + end] for bone in ("shoulder", "upper_arm", "lower_arm", "hand")]
            for part, before, after in zip(parts, chain, chain[1:]):
                parts[part].append((time, tuple((before.transposed() @ after).to_quaternion())))
        joints[end] = {part: Curve(values, period, True, True) for part, values in parts.items()}
    count, result = round(seconds * RATE), []
    for number in range(count + 1):
        time = number / RATE if not (loop and number == count) else 0.0
        near = 1.0 if loop else min(1.0, time / 0.15, (seconds - time) / 0.15)  # who comes early or late still begins and ends with the others
        state = {what: curve.at(time + lead.get(what, 0) * near) for what, curve in curves.items()}
        turned, place = figure.trunk(state)
        for side, end in ((-1, "_r"), (1, "_l")):
            figure.leg(end, side, state["foot" + end], turned, place, "leg" + end)
            before = turned["shoulder" + end]
            for part, bone in (("upper", "upper_arm"), ("lower", "lower_arm"), ("hand", "hand")):
                before = turned[bone + end] = before @ Quaternion(joints[end][part].at(time - lag.get(part, 0) * near)).to_matrix()
        finish(figure, state, turned)
        result.append((turned, place["hips"]))
    return result


def finish(figure, state, turned):
    figure.fingers("_l", 1, state["grip_l"], turned)
    figure.fingers("_r", -1, GRIP, turned)
