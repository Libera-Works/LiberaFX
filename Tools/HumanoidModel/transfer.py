"""The sword movements (#449), taken over from a library of movements onto our own figure.

Source: "Universal Animation Library 2" by Quaternius, the free standard version, CC0 1.0: https://quaternius.com/packs/universalanimationlibrary2.html
The library is not in this repository. Write-HumanoidModel.py is given its file Unreal-Godot/UAL2_Standard_RM.glb. README.md beside this file says more.

Only movement is taken: how each bone turns since its resting pose. The figure keeps its own lengths:
  the trunk, the arms and the hands turn as in the source; the sword stands in the hand as our grip says;
  the hips go the way of the source, scaled by the length of the legs;
  the feet are set down by us. A clip says when a foot stands (PLANTS). It then stays exactly on its place, and the leg reaches for it. Between two
  places it goes the way of the source, with a small lift where the source drags it over the floor.
A clip begins and ends in the first pose of Idle: what is different there fades out after the beginning and comes in before the end.
"""
import hashlib
import math
from pathlib import Path

from mathutils import Quaternion, Vector

from HumanoidModel.figure import figure as figure_shape
from HumanoidModel.rig import GRIP, LOOSE, Curve, mapped

LIBRARY = "Universal Animation Library 2 [Standard], UAL2_Standard_RM.glb"
LIBRARY_SHA256 = "814eee878f82934992d3ea746c539df25e981487109c591f5efbb8dd03286f99"
SOURCE_RATE = 30

# Clips of the source, one after the other (the next one begins with the last pose of the one before), and, in frames of the source:
#   plants: (from, to) while the ball of a foot stands still, and perhaps metres that it stands further ahead than in the source, where a foot in the
#   air would have to reach the floor; before and after it is on its way, at least 'lift' metres high in the middle;
#   begin, end: how long the difference to Idle takes to fade; hits: when the blade passes the front.
CLIPS = {
    "SwordSwing": {"clips": ("Sword_Regular_A", "Sword_Regular_A_Rec"), "begin": 9, "end": 22, "hits": (7.2,),
        "plants": {"_l": [(0, 5), (9, 17), (26, 42)], "_r": [(0, 0), (5, 42)]}},
    "SwordCombo": {"clips": ("Sword_Regular_Combo",), "begin": 9, "end": 22, "hits": (7.2, 21.6, 46.9),
        "plants": {"_l": [(0, 5), (9, 20), (23, 33), (47, 69), (74, 90)], "_r": [(0, 0), (5, 33), (36, 37), (47, 59, 0.13), (67, 90)]}},
}
FLOOR = (0.012, 0.025)  # metres: the lowest that the tip of the blade goes, and how softly it is stopped there
LIFT = 0.10  # of the length of a step, at most 0.06 m

# Our bone: the bone of the source whose turn it takes.
TRUNK = {"hips": "pelvis", "spine": "spine_02", "chest": "spine_03", "neck": "neck_01", "head": "Head"}
SIDES = {"shoulder": "clavicle", "foot": "foot", "toes": "ball"}
PLACES = ["root"] + [name + end for end in ("_l", "_r") for name in ("thigh", "ball", "foot")]
FINGERS = ("index", "middle", "ring")


def smooth(part):
    part = min(1.0, max(0.0, part))
    return part * part * part * (part * (6 * part - 15) + 10)


class Library:
    """The clips of the source: for each bone its resting place and curves of how it has turned since then."""

    def __init__(self, path):
        import bpy
        found = hashlib.sha256(Path(path).read_bytes()).hexdigest()
        if found != LIBRARY_SHA256:
            raise SystemExit(f"{path} is not the file these movements were fitted to ({LIBRARY}): SHA-256 {found}")
        bpy.ops.wm.read_factory_settings(use_empty=True)
        scene = bpy.context.scene
        scene.render.fps = SOURCE_RATE
        bpy.ops.import_scene.gltf(filepath=str(path))
        rig = next(one for one in bpy.data.objects if one.type == "ARMATURE")
        for track in rig.animation_data.nla_tracks:
            track.mute = True
        self.head = {bone.name: rig.matrix_world @ bone.head_local for bone in rig.data.bones}
        rest = {bone.name: (rig.matrix_world @ bone.matrix_local).to_quaternion() for bone in rig.data.bones}
        self.clips = {}
        for title, plan in CLIPS.items():
            frames = []
            for part, name in enumerate(plan["clips"]):
                taken = bpy.data.actions[name]
                rig.animation_data.action, rig.animation_data.action_slot = taken, taken.slots[0]
                for number in range(1 if part else 0, round(taken.frame_range[1]) + 1):
                    scene.frame_set(number)
                    pose = {bone.name: rig.matrix_world @ bone.matrix for bone in rig.pose.bones}
                    frames.append(({bone: matrix.to_quaternion() @ rest[bone].inverted() for bone, matrix in pose.items()}, {bone: pose[bone].to_translation() for bone in PLACES}))
            self.clips[title] = (len(frames) - 1,
                {bone: Curve([(number, tuple(turns[bone])) for number, (turns, _) in enumerate(frames)], turns=True, flowing=True) for bone in rest},
                {bone: Curve([(number, tuple(places[bone])) for number, (_, places) in enumerate(frames)], flowing=True) for bone in PLACES})


def hinge(a, b, c):
    """The axis of the joint b, from the small bend that it has at rest."""
    return (c - a).cross((b - a) - (c - a) * ((b - a).dot(c - a) / (c - a).length_squared)).normalized()


class Transfer:
    def __init__(self, figure, library, title, idle):
        self.figure, self.bones, self.plan, self.source = figure, figure.bones, CLIPS[title], library.head
        self.last, self.turns, self.places = library.clips[title]
        bones, source = self.bones, self.source
        self.scale = ((bones.head["lower_leg_l"] - bones.head["upper_leg_l"]).length + (bones.head["foot_l"] - bones.head["lower_leg_l"]).length) \
            / ((source["calf_l"] - source["thigh_l"]).length + (source["foot_l"] - source["calf_l"]).length)
        self.soles = {end: [(next(iter(weights)), point) for point, weights in zip(*self.shape()) if next(iter(weights)) in ("foot" + end, "toes" + end)] for end in ("_l", "_r")}
        self.idle, self.idle_hips = idle
        self.idle_ball = {end: self.ball_of_idle(end) for end in ("_l", "_r")}
        first, last = self.taken(0), self.taken(self.last)
        # The shoulders of the two figures hang differently, so theirs count from the first pose.
        self.shoulders = {end: first["shoulder" + end].inverted() @ self.idle_local("shoulder" + end) for end in ("_l", "_r")}
        for pose in (first, last):
            for end in ("_l", "_r"):
                pose["shoulder" + end] = pose["shoulder" + end] @ self.shoulders[end]
        self.begins = {what: pose.inverted() @ self.idle_local(what) for what, pose in first.items()}
        self.ends = {what: pose.inverted() @ self.idle_local(what) for what, pose in last.items()}
        # Where the figure has gone at the end: where the feet of the source stand, less where ours stand in Idle.
        middle = sum(((self.stands(end, len(self.plan["plants"][end]) - 1) - self.idle_ball[end]) for end in ("_l", "_r")), Vector((0, 0, 0))) / 2
        self.travel = Vector((0.0, middle.y, 0.0))
        self.feet = {end: self.steps(end) for end in ("_l", "_r")}
        self.rolled = {end: [self.rolling(end, begin, stop) for begin, stop, _ in self.feet[end][:-1]] + [{}] for end in ("_l", "_r")}
        self.hips_begin = self.idle_hips - self.hips_of_source(0, self.idle["hips"])
        self.hips_end = self.idle_hips + self.travel - self.hips_of_source(self.last, self.idle["hips"])

    def shape(self):
        shape = figure_shape(self.bones)
        return shape.points, shape.weights

    # ---- The source, in our sizes ----

    def turn(self, bone, frame):
        return Quaternion(self.turns[bone].at(frame))

    def place(self, bone, frame):
        return Vector(self.places[bone].at(frame)) * self.scale

    def taken(self, frame):
        """How each of our bones turns against its parent, as the source has it; feet, toes and knees against the world."""
        bones, source, turned = self.bones, self.source, {}
        for ours, theirs in TRUNK.items():
            turned[ours] = self.turn(theirs, frame)
        for end in ("_l", "_r"):
            for ours, theirs in SIDES.items():
                turned[ours + end] = self.turn(theirs + end, frame)
            for upper, lower, tip, names in (("upper_arm", "lower_arm", "hand", ("upperarm", "lowerarm", "hand")), ("upper_leg", "lower_leg", "foot", ("thigh", "calf", "foot"))):
                a, b, c = (bones.head[name + end] for name in (upper, lower, tip))
                x, y, z = (source[name + end] for name in names)
                own, other = hinge(a, b, c), hinge(x, y, z)
                for bone, theirs, along, way in ((upper, names[0], b - a, y - x), (lower, names[1], c - b, z - y)):
                    now = self.turn(theirs + end, frame)
                    turned[bone + end] = mapped(along, own, now @ way, now @ other).to_quaternion()
            along, palm, _ = bones.hand[end]
            now = self.turn("hand" + end, frame)
            turned["hand" + end] = mapped(along, palm, now @ (source["middle_01" + end] - source["hand" + end]), now @ Vector((0, 0, -1))).to_quaternion()  # it rests with the palms down
            arm = {bone + end: turned[bone + end].to_matrix() for bone in ("lower_arm", "hand")}
            self.figure.share_twist(end, arm)
            turned["lower_arm" + end] = arm["lower_arm" + end].to_quaternion()
        result = {}
        for ours, now in turned.items():
            parent = bones.parent[ours]
            result[ours] = turned[parent].inverted() @ now if parent in turned and not ours.startswith(("foot", "toes", "upper_leg", "lower_leg")) else now
        return result

    def curl(self, end, frame):
        """How far the fingers are bent: at the knuckles, and behind them."""
        bones, hand = self.source, self.turn("hand" + end, frame)
        axis = (bones["middle_01" + end] - bones["hand" + end]).cross(Vector((0, 0, -1))).normalized()

        def bent(before, after):
            loose = before.inverted() @ after
            return math.degrees(2 * math.atan2(Vector((loose.x, loose.y, loose.z)).dot(axis), abs(loose.w)) * (1 if loose.w >= 0 else -1))

        first = sum(bent(hand, self.turn(f"{finger}_01{end}", frame)) for finger in FINGERS) / len(FINGERS)
        second = sum(bent(self.turn(f"{finger}_01{end}", frame), self.turn(f"{finger}_03{end}", frame)) for finger in FINGERS) / len(FINGERS)
        return first, second * 0.8, LOOSE[2]

    def hips_of_source(self, frame, hips):
        """The hips' place that brings the middle between our hip joints where it is in the source."""
        bones = self.bones
        middle = (self.place("thigh_l", frame) + self.place("thigh_r", frame)) / 2
        middle.z += bones.head["foot_l"].z - self.source["foot_l"].z * self.scale
        return middle - hips @ ((bones.head["upper_leg_l"] + bones.head["upper_leg_r"]) / 2 - bones.head["hips"])

    # ---- Idle ----

    def idle_local(self, what):
        turned, parent = self.idle, self.bones.parent[what]
        if parent == "root" or what.startswith(("foot", "toes", "upper_leg", "lower_leg")):
            return turned[what].to_quaternion()
        return (turned[parent].transposed() @ turned[what]).to_quaternion()

    def ball_of_idle(self, end):
        bones, place = self.bones, self.idle_hips
        for bone, parent in (("upper_leg", "hips"), ("lower_leg", "upper_leg"), ("foot", "lower_leg"), ("toes", "foot")):
            parent = parent if parent == "hips" else parent + end
            place = place + self.idle[parent] @ (bones.head[bone + end] - bones.head[parent])
        return Vector((place.x, place.y, 0))

    # ---- The feet ----

    def stands(self, end, number):
        """Where the source has the ball of a foot, on average, while it stands."""
        begin, stop, *ahead = self.plan["plants"][end][number]
        found = [self.place("ball" + end, frame) for frame in range(begin, stop + 1)]
        middle = sum(found, Vector((0, 0, 0))) / len(found)
        return Vector((middle.x, middle.y - sum(ahead), 0))

    def steps(self, end):
        """(from, to, place) of each stand. The first is Idle's, the last Idle's at the end of the way."""
        plants = self.plan["plants"][end]
        places = [self.stands(end, number) for number in range(len(plants))]
        places[0], places[-1] = self.idle_ball[end], self.idle_ball[end] + self.travel
        return [(begin, stop, place) for (begin, stop, *_), place in zip(plants, places)]

    def fades(self, frame):
        """How much of the difference to Idle is still there after the beginning, and already there before the end."""
        return 1 - smooth(frame / self.plan["begin"]), smooth(1 - (self.last - frame) / self.plan["end"])

    def faded(self, what, now, fades):
        none = Quaternion()
        return now @ none.slerp(self.begins[what], fades[0]) @ none.slerp(self.ends[what], fades[1])

    def sole(self, end, frame):
        """The points of a sole, seen from the ball."""
        foot, toes = (self.faded(ours, self.turn(theirs, frame), self.fades(frame)).to_matrix() for ours, theirs in (("foot" + end, "foot" + end), ("toes" + end, "ball" + end)))
        ball = self.bones.head["toes" + end]
        return [(foot if bone.startswith("foot") else toes) @ (point - ball) for bone, point in self.soles[end]]

    def rolling(self, end, begin, stop):
        """How far the ball goes in each half frame of a stand, so that the points that carry the foot stay: a foot may roll over its toes."""
        moved, result, before = Vector((0, 0, 0)), {begin: Vector((0, 0, 0))}, self.sole(end, begin)
        for half in range(2 * begin + 1, 2 * stop + 1):
            now = self.sole(end, half / 2)
            low, lower = min(point.z for point in before), min(point.z for point in now)
            steps = [b - a for a, b in zip(before, now) if a.z < low + 0.002 and b.z < lower + 0.002]
            if steps:
                step = min(steps, key=lambda step: math.hypot(step.x, step.y))
                moved = moved - Vector((step.x, step.y, 0))
            result[half / 2], before = moved, now
        return result

    def ball(self, end, frame):
        """The ball's place on the ground, and how high the lowest point of the foot is."""
        steps, rolled = self.feet[end], self.rolled[end]
        for (begin, stop, place), way in zip(steps, rolled):
            if begin <= frame <= stop:
                low = math.floor(frame * 2) / 2
                near, far = way.get(low, Vector((0, 0, 0))), way.get(low + 0.5, way.get(low, Vector((0, 0, 0))))
                return place + near.lerp(far, (frame - low) * 2), 0.0
        number = next(number for number, (one, two) in enumerate(zip(steps, steps[1:])) if one[1] < frame < two[0])
        before, after = steps[number], steps[number + 1]
        before = (*before[:2], before[2] + rolled[number][before[1]])
        part = (frame - before[1]) / (after[0] - before[1])
        now, gone, come = (self.place("ball" + end, at) for at in (frame, before[1], after[0]))
        place = now + (before[2] - gone).lerp(after[2] - come, smooth(part))
        bump = min(0.06, (after[2] - before[2]).length * LIFT) * math.sin(math.pi * part) ** 0.75
        # The source's own height, from its three points of a sole.
        foot, toes = self.turn("foot" + end, frame), self.turn("ball" + end, frame)
        rest, ankle = self.source, self.place("foot" + end, frame) / self.scale
        heel = ankle + foot @ (Vector((rest["foot" + end].x, rest["foot" + end].y + 0.05, 0)) - rest["foot" + end])
        middle = now / self.scale - Vector((0, 0, rest["ball" + end].z))
        tip = now / self.scale + toes @ Vector((0, -0.079, -rest["ball" + end].z))
        near = smooth(min(part, 1 - part) * 4)  # it leaves the ground and meets it without a jump
        return Vector((place.x, place.y, 0)), max(bump, near * min(heel.z, middle.z, tip.z) * self.scale)

    # ---- The blade ----

    def keep_blade_up(self, turned, hips):
        """Our sword is longer than the hand of the source knows: where its tip would come to the floor, the wrist lifts it, softly."""
        bones, place, before = self.bones, hips, "hips"
        for bone in ("spine", "chest", "shoulder_r", "upper_arm_r", "lower_arm_r", "hand_r"):
            place, before = place + turned[before] @ (bones.head[bone] - bones.head[before]), bone
        reach = bones.head["weapon_tip_r"] - bones.head["hand_r"]
        now = turned["hand_r"] @ reach
        height = place.z + now.z
        soft = FLOOR[0] + FLOOR[1] * math.log(1 + math.exp(min(50.0, (height - FLOOR[0]) / FLOOR[1])))
        if soft - height < 1e-5 or height > 0.4:
            return
        wanted = (soft - place.z) / now.length
        angle = math.asin(max(-1.0, min(1.0, wanted))) - math.asin(now.z / now.length)
        up = now.cross(Vector((0, 0, 1))).normalized()
        turned["hand_r"] = Quaternion(up, angle).to_matrix() @ turned["hand_r"]

    # ---- All together ----

    def frame(self, frame):
        figure, bones = self.figure, self.bones
        begin, end_part = fades = self.fades(frame)
        local = self.taken(frame)
        for end in ("_l", "_r"):
            local["shoulder" + end] = local["shoulder" + end] @ self.shoulders[end]
        for what, now in local.items():
            local[what] = self.faded(what, now, fades)
        turned = {"root": self.idle["root"].copy()}
        for what in bones.order:
            if what in local:
                parent = bones.parent[what]
                free = parent == "root" or what.startswith(("foot", "toes", "upper_leg", "lower_leg"))
                turned[what] = local[what].to_matrix() if free else turned[parent] @ local[what].to_matrix()
        hips = self.hips_of_source(frame, turned["hips"]) + self.hips_begin * begin + self.hips_end * end_part
        goals = {}
        for end in ("_l", "_r"):
            ball, height = self.ball(end, frame)
            ankle, toes = bones.head["foot" + end], bones.head["toes" + end]
            goal = ball - turned["foot" + end] @ (toes - ankle)
            lowest = min((turned[bone] @ (point - bones.head[bone]) + (goal if bone.startswith("foot") else ball)).z for bone, point in self.soles[end])
            goals[end] = goal + Vector((0, 0, height - lowest))
        # Where the legs are too short for the step, the hips go down.
        length = (bones.head["lower_leg_l"] - bones.head["upper_leg_l"]).length + (bones.head["foot_l"] - bones.head["lower_leg_l"]).length
        sunk = 0.0
        while sunk < 0.2 and max((goals[end] - hips - turned["hips"] @ (bones.head["upper_leg" + end] - bones.head["hips"])).length for end in goals) > length * 0.996:
            hips.z -= 0.001
            sunk += 0.001
        self.keep_blade_up(turned, hips)
        for end, goal in goals.items():
            upper, lower = "upper_leg" + end, "lower_leg" + end
            start = hips + turned["hips"] @ (bones.head[upper] - bones.head["hips"])
            axis = turned[lower] @ hinge(bones.head[upper], bones.head[lower], bones.head["foot" + end])
            figure.bent(upper, lower, start, goal, axis.cross(goal - start), turned, "leg" + end)
        curl, first, last = self.curl("_l", frame), self.curl("_l", 0), self.curl("_l", self.last)
        figure.fingers("_l", 1, [now + (rest - a) * begin + (rest - b) * end_part for now, rest, a, b in zip(curl, LOOSE, first, last)], turned)
        figure.fingers("_r", -1, GRIP, turned)
        return turned, hips, sunk


def sword_frames(figure, library, title, idle, rate):
    """For each key: the turn of every bone, the place of the hips and of the root, and the plan with the way the figure has gone."""
    figure.stretch = {}
    transfer = Transfer(figure, library, title, idle)
    result, sunk, far = [], 0.0, 0.0
    count = round(transfer.last / SOURCE_RATE * rate)
    ways = [transfer.places["root"].at(transfer.last * part / 10)[1] for part in (0, 10)]
    for number in range(count + 1):
        frame = number * SOURCE_RATE / rate
        turned, hips, down = transfer.frame(frame)
        # The root goes as in the source, but never back.
        far = max(far, (transfer.places["root"].at(frame)[1] - ways[0]) / (ways[1] - ways[0]))
        result.append((turned, hips, transfer.travel * min(1.0, far)))
        sunk = max(sunk, down)
    print(f"{title}: from {' and '.join(transfer.plan['clips'])}; the hips go down by {sunk * 1000:.0f} mm at most, so that the feet reach")
    return result, {"travel": tuple(transfer.travel), "hits": [hit / SOURCE_RATE for hit in transfer.plan["hits"]]}
