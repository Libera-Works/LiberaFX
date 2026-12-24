"""How a pose becomes the turn of every bone: curves between keys, legs and arms that reach, hands that hold (#449)."""
import math

from mathutils import Matrix, Quaternion, Vector

from HumanoidModel.figure import FRONT, mirrored

# How far the fingers are bent: at the knuckles, behind them, and the thumb.
GRIP, LOOSE, OPEN = (74, 98, 62), (42, 54, 30), (-6, 6, -16)


class Curve:
    """Values at times, joined without corners and without swinging beyond a key: a key that is an end of the way has the speed 0."""

    def __init__(self, keys, loop=0.0, turns=False, flowing=False):
        self.keys, self.loop, self.turns = sorted(keys, key=lambda key: key[0]), loop, turns
        values = [list(value) for _, value in self.keys]
        if turns:
            for before, value in zip(values, values[1:]):
                if sum(a * b for a, b in zip(before, value)) < 0:
                    value[:] = [-part for part in value]
        self.times, self.values = [time for time, _ in self.keys], values
        count = len(values)
        if loop:
            self.times.append(self.times[0] + loop)
            same = not turns or sum(a * b for a, b in zip(values[-1], values[0])) >= 0
            values.append([part if same else -part for part in values[0]])
        rises = [[(b - a) / (self.times[i + 1] - self.times[i]) for a, b in zip(values[i], values[i + 1])] for i in range(len(values) - 1)]
        self.speeds = []
        for i in range(len(values)):
            if 0 < i < len(values) - 1:
                before, after, one, two = rises[i - 1], rises[i], self.times[i] - self.times[i - 1], self.times[i + 1] - self.times[i]
            elif loop and count > 1:
                before, after, one, two = rises[-1], rises[0], self.times[-1] - self.times[-2], self.times[1] - self.times[0]
            else:
                self.speeds.append([0.0] * len(values[0]))
                continue
            if flowing:  # as fast through a key as the way around it asks for, so a cut does not falter at its keys
                self.speeds.append([math.copysign(min(abs(a * two + b * one) / (one + two), 3 * abs(a), 3 * abs(b)), a) if a * b > 0 else 0.0 for a, b in zip(before, after)])
                continue
            first, second = 2 * two + one, two + 2 * one
            self.speeds.append([(first + second) / (first / a + second / b) if a * b > 0 else 0.0 for a, b in zip(before, after)])

    def at(self, time):
        if self.loop:
            time = (time - self.times[0]) % self.loop + self.times[0]
        if time <= self.times[0] or len(self.times) == 1:
            return self.values[0]
        if time >= self.times[-1]:
            return self.values[-1]
        i = next(i for i in range(len(self.times) - 1) if time < self.times[i + 1])
        width = self.times[i + 1] - self.times[i]
        t = (time - self.times[i]) / width
        a, b, c, d = 2 * t**3 - 3 * t**2 + 1, (t**3 - 2 * t**2 + t) * width, 3 * t**2 - 2 * t**3, (t**3 - t**2) * width
        value = [a * p + b * m + c * q + d * n for p, m, q, n in zip(self.values[i], self.speeds[i], self.values[i + 1], self.speeds[i + 1])]
        if self.turns:
            size = math.sqrt(sum(part * part for part in value))
            value = [part / size for part in value]
        return value


def turn(axis, degrees):
    return Matrix.Rotation(math.radians(degrees), 3, axis)


def body(yaw=0.0, pitch=0.0, roll=0.0):
    """Degrees: to the left, forwards, and leaning to the left."""
    return turn("Z", yaw) @ turn("X", pitch) @ turn("Y", roll)


def leaning(yaw=0.0, forward=0.0, left=0.0):
    """Degrees: turned to the left, then leaned to the world's front and left, wherever it looks."""
    return turn("X", forward) @ turn("Y", left) @ turn("Z", yaw)


def frame(first, second):
    """Axes from a direction and another one that need not stand square on it."""
    first = first.normalized()
    second = (second - first * second.dot(first)).normalized()
    return Matrix((first, second, first.cross(second))).transposed()


def mapped(rest_first, rest_second, first, second):
    return frame(first, second) @ frame(rest_first, rest_second).transposed()


class Figure:
    """Turns what a movement says (hips, chest, feet, hands) into the turn of every bone."""

    def __init__(self, bones):
        self.bones, self.stretch = bones, {}

    def trunk(self, state):
        bones, turned, place = self.bones, {"root": Matrix.Identity(3)}, {"root": Vector((0, 0, 0))}
        place["hips"] = bones.head["hips"] + Vector(state["hips"])
        if "turn" in state:
            turned["hips"] = body(*state["turn"])
            turned["spine"] = turned["hips"] @ body(*(part * 0.45 for part in state["bend"]))
            turned["chest"] = turned["hips"] @ body(*state["bend"])
        else:
            turned["hips"], turned["chest"] = leaning(*state["pelvis"]), leaning(*state["chest"])
            turned["spine"] = turned["hips"].to_quaternion().slerp(turned["chest"].to_quaternion(), 0.45).to_matrix()
        look = body(*state["look"])
        turned["neck"] = turned["chest"].to_quaternion().slerp(look.to_quaternion(), 0.45).to_matrix()
        turned["head"] = look
        for side, end in ((1, "_l"), (-1, "_r")):
            up, forward = state["shrug" + end]
            turned["shoulder" + end] = turned["chest"] @ turn("Z", -forward * side) @ turn("Y", -up * side)
        for name in ("spine", "chest", "neck", "head", "shoulder_l", "shoulder_r", "upper_arm_l", "upper_arm_r", "upper_leg_l", "upper_leg_r"):
            self.follow(name, turned, place)
        return turned, place

    def follow(self, name, turned, place):
        parent = self.bones.parent[name]
        place[name] = place[parent] + turned[parent] @ (self.bones.head[name] - self.bones.head[parent])

    def bent(self, upper, lower, start, goal, pole, turned, what):
        """Two bones that reach from a place to another; the joint between them goes to the side of the pole."""
        bones = self.bones
        a, b, c = bones.head[upper], bones.head[lower], bones.tail[lower]
        one, two = (b - a).length, (c - b).length
        way = goal - start
        reach = way.length
        self.stretch[what] = max(self.stretch.get(what, 0), reach / (one + two))
        reach = min(reach, (one + two) * (0.9995 if upper.startswith("upper_leg") else 0.997))  # an arm never locks
        way.normalize()
        out = (pole - way * pole.dot(way)).normalized()
        near = (one * one - two * two + reach * reach) / (2 * reach)
        middle = start + way * near + out * math.sqrt(max(one * one - near * near, 0))
        end = start + way * reach
        rest_out = (b - a) - (c - a) * ((b - a).dot(c - a) / (c - a).length_squared)
        rest_hinge, hinge = (c - a).cross(rest_out), way.cross(out)
        turned[upper] = mapped(b - a, rest_hinge, middle - start, hinge)
        turned[lower] = mapped(c - b, rest_hinge, end - middle, hinge)

    def ankle_goal(self, end, side, foot):
        x, y, yaw, tilt, lift = foot
        flat = Matrix.Rotation(math.radians(yaw), 3, "Z")
        ankle, ball = mirrored(self.bones.head["foot" + end], side), mirrored(self.bones.head["toes" + end], side)
        ankle.x = ball.x = 0
        if tilt >= 0:  # it stands on its round heel and rolls there
            radius = 0.055
            pivot = Vector((0, 0.030, radius))
            roll = Vector((0, radius * math.radians(tilt), 0))
        else:  # the heel is up, and the toes lie on the ground
            pivot, roll = ball, Vector((0, 0, 0))
        return Vector((x, y - ankle.y, lift)) + flat @ (pivot + roll + turn("X", -tilt) @ (ankle - pivot))

    def leg_reach(self, end, side, foot, place):
        """How far the ankle is from the hip, as a part of the leg's length."""
        bones = self.bones
        a, b, c = (bones.head[name + end] for name in ("upper_leg", "lower_leg", "foot"))
        return (self.ankle_goal(end, side, foot) - place["upper_leg" + end]).length / ((b - a).length + (c - b).length)

    def leg(self, end, side, foot, turned, place, what, heading=0.0):
        yaw, tilt, lift = foot[2:]
        flat = Matrix.Rotation(math.radians(yaw), 3, "Z")
        turned["foot" + end] = flat @ turn("X", -tilt)
        goal = self.ankle_goal(end, side, foot)
        knee = Matrix.Rotation(math.radians(yaw * 0.7 + heading * 0.3 + 4 * side), 3, "Z") @ FRONT
        self.bent("upper_leg" + end, "lower_leg" + end, place["upper_leg" + end], goal, knee, turned, what)
        turned["toes" + end] = flat @ turn("X", -tilt * (1 - foot_flat(tilt, lift)))

    def arm(self, end, side, goal, pole, first, second, turned, place, what):
        """The hand at a place. first and second: for the right hand blade and edge, for the left one fingers and palm."""
        self.bent("upper_arm" + end, "lower_arm" + end, place["upper_arm" + end], goal, pole, turned, what)
        along, palm, _ = self.bones.hand[end]
        rest = (self.bones.tail["weapon" + end] - self.bones.head["weapon" + end], self.bones.toward["weapon" + end]) if side < 0 else (along, palm)
        turned["hand" + end] = mapped(*rest, first, second)
        self.share_twist(end, turned)

    def share_twist(self, end, turned):
        """The forearm takes half of the hand's twist."""
        axis = (self.bones.tail["lower_arm" + end] - self.bones.head["lower_arm" + end]).normalized()
        loose = (turned["lower_arm" + end].transposed() @ turned["hand" + end]).to_quaternion()
        twist = 2 * math.atan2(Vector((loose.x, loose.y, loose.z)).dot(axis), loose.w)
        twist = (twist + math.pi) % (2 * math.pi) - math.pi
        turned["lower_arm" + end] = turned["lower_arm" + end] @ Quaternion(axis, twist * 0.5).to_matrix()

    def fingers(self, end, side, curl, turned):
        along, palm, thumb = self.bones.hand[end]
        first, second, opposed = curl
        axis = along.cross(palm)
        turned["fingers_01" + end] = turned["hand" + end] @ Matrix.Rotation(math.radians(first), 3, axis)
        turned["fingers_02" + end] = turned["fingers_01" + end] @ Matrix.Rotation(math.radians(second), 3, axis)
        across = (palm * 0.8 + along * 0.3).cross(-thumb).normalized()
        turned["thumb_01" + end] = turned["hand" + end] @ Matrix.Rotation(math.radians(opposed * 0.45), 3, across)
        turned["thumb_02" + end] = turned["thumb_01" + end] @ Matrix.Rotation(math.radians(opposed * 0.75), 3, across)
        turned["weapon" + end] = turned["hand" + end]
        if side < 0:
            turned["weapon_tip" + end] = turned["hand" + end]


def foot_flat(tilt, lift):
    """1 while the toes lie on the ground under a raised heel, less when the foot is in the air, 0 when they go with the foot."""
    return 0.0 if tilt >= 0 else 1 - 0.8 * min(1.0, lift / 0.06) ** 2
