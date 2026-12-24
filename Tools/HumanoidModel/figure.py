"""The figure's bones and shape, and what it holds (#449). Written from numbers; X is its left, -Y its front and Z is up."""
import math

from mathutils import Matrix, Vector

FRONT, LEFT, UP = Vector((0, -1, 0)), Vector((1, 0, 0)), Vector((0, 0, 1))
SHELL, JOINT, STEEL = 0, 1, 2
MATERIALS = [("Shell", (0.80, 0.74, 0.62), 0.0, 0.55), ("Joint", (0.035, 0.075, 0.10), 0.0, 0.45), ("Steel", (0.82, 0.88, 0.95), 0.1, 0.3)]
BLADE_TILT = math.radians(24)  # how far the blade leans from the thumb towards the fingers
SWORD = 0.93  # metres from the middle of the right hand's grip to the tip


def direction(*parts):
    return Vector(parts).normalized()


def mirrored(vector, side):
    return Vector((vector.x * side, vector.y, vector.z))


class Skeleton:
    """Where each bone begins and ends at rest. Names say what a bone moves; _l and _r are the figure's own left and right."""

    def __init__(self, blade=SWORD):
        self.blade = blade
        self.order, self.parent, self.head, self.tail, self.toward = [], {}, {}, {}, {}
        self.add("root", None, (0, 0, 0), (0, 0, 0.2), FRONT)  # unturned in the file
        self.add("hips", "root", (0, 0, 0.98), (0, 0, 1.06), FRONT)
        self.add("spine", "hips", (0, 0, 1.06), (0, 0, 1.20), FRONT)
        self.add("chest", "spine", (0, 0, 1.20), (0, 0.01, 1.485), FRONT)
        self.add("neck", "chest", (0, 0.01, 1.485), (0, 0, 1.575), FRONT)
        self.add("head", "neck", (0, 0, 1.575), (0, 0, 1.80), FRONT)
        self.hand = {}
        for side, end in ((1, "_l"), (-1, "_r")):
            self.limbs(side, end)

    def add(self, name, parent, head, tail, toward):
        self.order.append(name)
        self.parent[name], self.head[name], self.tail[name], self.toward[name] = parent, Vector(head), Vector(tail), Vector(toward)

    def limbs(self, side, end):
        def at(x, y, z):
            return Vector((x * side, y, z))
        shoulder = at(0.200, 0.01, 1.420)
        down = direction(0.62 * side, 0, -0.785)
        fore = direction(0.60 * side, -0.14, -0.785)
        elbow = shoulder + down * 0.285
        wrist = elbow + fore * 0.255
        # The axes of a hand: along the fingers, out of the palm, and to the side of the thumb.
        along = fore
        palm = Vector((-0.785 * side, 0, -0.62))
        palm = (palm - along * palm.dot(along)).normalized()
        thumb = palm.cross(along) * side  # with the palm to the thigh, the thumb is in front
        self.hand[end] = (along, palm, thumb)
        self.add("shoulder" + end, "chest", at(0.035, 0.005, 1.425), shoulder, FRONT)
        self.add("upper_arm" + end, "shoulder" + end, shoulder, elbow, FRONT)
        self.add("lower_arm" + end, "upper_arm" + end, elbow, wrist, FRONT)
        knuckles = wrist + along * 0.098
        self.add("hand" + end, "lower_arm" + end, wrist, knuckles, palm)
        self.add("fingers_01" + end, "hand" + end, knuckles, knuckles + along * 0.044, palm)
        self.add("fingers_02" + end, "fingers_01" + end, knuckles + along * 0.044, knuckles + along * 0.09, palm)
        base = wrist + along * 0.032 + thumb * 0.036 + palm * 0.006
        out = (along * 0.72 + thumb * 0.58 + palm * 0.38).normalized()
        self.add("thumb_01" + end, "hand" + end, base, base + out * 0.038, palm)
        self.add("thumb_02" + end, "thumb_01" + end, base + out * 0.038, base + out * 0.072, palm)
        # The socket: the middle of what the hand holds. Its bone points along the blade, and the edge that cuts looks to 'toward'.
        grip = wrist + along * 0.071 + palm * 0.037
        blade = thumb * math.cos(BLADE_TILT) + along * math.sin(BLADE_TILT)
        edge = along * math.cos(BLADE_TILT) - thumb * math.sin(BLADE_TILT)
        self.add("weapon" + end, "hand" + end, grip, grip + blade * 0.1, edge)
        if side < 0:
            self.add("weapon_tip" + end, "weapon" + end, grip + blade * self.blade, grip + blade * (self.blade + 0.05), edge)
        self.add("upper_leg" + end, "hips", at(0.108, 0, 0.94), at(0.110, -0.015, 0.51), FRONT)
        self.add("lower_leg" + end, "upper_leg" + end, at(0.110, -0.015, 0.51), at(0.112, 0.02, 0.09), FRONT)
        self.add("foot" + end, "lower_leg" + end, at(0.112, 0.02, 0.09), at(0.112, -0.118, 0.03), UP)
        self.add("toes" + end, "foot" + end, at(0.112, -0.118, 0.03), at(0.112, -0.20, 0.025), UP)

    def axes(self, name):
        """The bone's own axes at rest: Y along it, Z to 'toward'."""
        y = (self.tail[name] - self.head[name]).normalized()
        z = self.toward[name] - y * self.toward[name].dot(y)
        z.normalize()
        return Matrix((y.cross(z), y, z)).transposed()


class Shape:
    def __init__(self):
        self.points, self.faces, self.materials, self.weights = [], [], [], []

    def loft(self, origin, along, front, rings, material, bone, segments=14, power=2.3, side=1):
        """Rings along an axis, closed at both ends. A ring: (place along the axis, half width, half depth, shift to the front, shift aside)."""
        along = along.normalized()
        front = (front - along * front.dot(along)).normalized()
        aside = front.cross(along)
        first = len(self.points)
        for ring in rings:
            place, width, depth, forward, off = (*ring, 0, 0)[:5]
            for segment in range(segments):
                angle = 2 * math.pi * (segment + 0.5) / segments
                x, y = math.cos(angle), math.sin(angle)
                x, y = math.copysign(abs(x) ** (2 / power), x), math.copysign(abs(y) ** (2 / power), y)
                point = origin + along * place + aside * (x * width + off) + front * (y * depth + forward)
                self.points.append(mirrored(point, side))
                self.weights.append(bone(point) if callable(bone) else {bone: 1.0})
        faces = [list(range(first, first + segments))[::-1]]
        for ring in range(len(rings) - 1):
            low, high = first + ring * segments, first + (ring + 1) * segments
            for segment in range(segments):
                after = (segment + 1) % segments
                faces.append([low + segment, low + after, high + after, high + segment])
        faces.append(list(range(first + (len(rings) - 1) * segments, first + len(rings) * segments)))
        self.close(faces if side > 0 else [face[::-1] for face in faces], material)

    def close(self, faces, material):
        """Adds the faces of one closed part, and fails when they look inwards."""
        volume = sum(self.points[face[0]].dot(self.points[b].cross(self.points[c])) for face in faces for b, c in zip(face[1:], face[2:]))
        if volume <= 0:
            raise SystemExit("A part is turned inside out.")
        self.faces += faces
        self.materials += [material] * len(faces)

    def ball(self, centre, radius, material, bone, segments=12, rings=6, along=UP, side=1):
        steps = [math.pi * (ring + 0.35) / (rings - 0.3) for ring in range(rings)]
        self.loft(centre, along, FRONT if abs(along.dot(FRONT)) < 0.9 else UP,
                  [(-radius * math.cos(step), radius * math.sin(step), radius * math.sin(step)) for step in steps], material, bone, segments, 2.0, side)


def between(height, marks):
    """Weights by height, from one bone to the next: marks are (height, bone), and halfway each has half."""
    for (low, below), (high, above) in zip(marks, marks[1:]):
        if height <= low:
            return {below: 1.0}
        if height < high:
            part = (height - low) / (high - low)
            part = part * part * (3 - 2 * part)
            return {below: 1 - part, above: part}
    return {marks[-1][1]: 1.0}


def figure(bones):
    shape = Shape()
    zero = Vector((0, 0, 0))
    # Head: an egg with a chin, and a side for the face that is a little flat. It says where the front is, without a face.
    shape.loft(zero, UP, FRONT, [(1.548, 0.032, 0.036, 0.034), (1.558, 0.050, 0.060, 0.029), (1.592, 0.069, 0.086, 0.018), (1.645, 0.085, 0.102, 0.005),
        (1.700, 0.091, 0.107, -0.004), (1.746, 0.083, 0.097, -0.008), (1.778, 0.059, 0.069, -0.010), (1.793, 0.027, 0.032, -0.010)], SHELL, "head", 16, 2.25)
    for number, point in enumerate(shape.points):
        if point.y < -0.045:
            shape.points[number] = Vector((point.x, -0.045 + (point.y + 0.045) * 0.66, point.z))
    shape.loft(zero, UP, FRONT, [(1.455, 0.052, 0.052, -0.008), (1.49, 0.043, 0.045, -0.008), (1.54, 0.039, 0.042, -0.002), (1.60, 0.041, 0.045, 0.002)], JOINT,
        lambda point: between(point.z, [(1.47, "chest"), (1.515, "neck"), (1.58, "head")]), 14, 2.0)
    # Trunk: two shells, and between them a soft waist that bends with three bones.
    shape.loft(zero, UP, FRONT, [(1.172, 0.084, 0.074), (1.184, 0.102, 0.088, 0.002), (1.26, 0.137, 0.110, 0.008), (1.345, 0.166, 0.119, 0.010), (1.405, 0.163, 0.107, 0.003),
        (1.452, 0.125, 0.086, -0.006), (1.482, 0.076, 0.064, -0.009), (1.490, 0.062, 0.055, -0.009)], SHELL, "chest", 18, 2.7)
    folds = [(1.02 + 0.0175 * step, 0.084 + (0.007 if step % 2 else 0), 0.070 + (0.007 if step % 2 else 0)) for step in range(12)]
    shape.loft(zero, UP, FRONT, folds, JOINT, lambda point: between(point.z, [(1.045, "hips"), (1.115, "spine"), (1.185, "chest")]), 16, 2.3)
    shape.loft(zero, UP, FRONT, [(0.858, 0.026, 0.046), (0.870, 0.040, 0.066), (0.915, 0.074, 0.094, -0.004), (0.965, 0.128, 0.107, -0.006), (1.005, 0.141, 0.104, -0.005),
        (1.042, 0.125, 0.092), (1.056, 0.104, 0.080)], SHELL, "hips", 18, 2.6)
    for side, end in ((1, "_l"), (-1, "_r")):
        limbs(shape, bones, side, end)
    return shape


def limbs(shape, bones, side, end):
    # The left side is written, and the right one is its mirror picture: loft and ball turn the points at the end.
    head = {name[:-2]: mirrored(bones.head[name], side) for name in bones.order if name.endswith(end)}
    tail = {name[:-2]: mirrored(bones.tail[name], side) for name in bones.order if name.endswith(end)}
    along, palm, thumb = (mirrored(axis, side) for axis in bones.hand[end])

    def limb(name, rings, front=FRONT, segments=12, power=2.3, origin=None, material=SHELL):
        shape.loft(head[name] if origin is None else origin, tail[name] - head[name], front, rings, material, name + end, segments, power, side)

    def ball(name, radius, segments=12, rings=6):
        shape.ball(head[name], radius, JOINT, name + end, segments, rings, tail[name] - head[name], side)

    ball("upper_arm", 0.054)
    limb("upper_arm", [(-0.042, 0.028, 0.032, 0, 0.016), (-0.034, 0.045, 0.050, 0, 0.013), (-0.008, 0.061, 0.067, 0, 0.007), (0.028, 0.066, 0.071, 0, 0.002), (0.080, 0.060, 0.062), (0.16, 0.049, 0.051), (0.230, 0.045, 0.047), (0.243, 0.037, 0.039)])
    ball("lower_arm", 0.042)
    # The forearms and shins open towards the end, like cuffs: that is the figure's own line.
    limb("lower_arm", [(0.030, 0.034, 0.034), (0.041, 0.042, 0.043), (0.10, 0.047, 0.049), (0.17, 0.055, 0.058), (0.212, 0.063, 0.067), (0.226, 0.061, 0.065), (0.222, 0.040, 0.042)])
    ball("hand", 0.029, 10, 6)
    limb("hand", [(0.012, 0.024, 0.014), (0.024, 0.034, 0.019), (0.060, 0.042, 0.021), (0.088, 0.042, 0.018), (0.097, 0.038, 0.013)], palm, 12, 3.0)
    for finger, (shift, size) in enumerate(((0.0315, 0.94), (0.0105, 1.04), (-0.0105, 1.0), (-0.0315, 0.84))):
        origin = thumb * shift
        limb("fingers_01", [(-0.004, 0.0075, 0.0075), (0.004, 0.0098, 0.0095), (0.040 * size, 0.0092, 0.0090), (0.046 * size, 0.007, 0.007)], palm, 8, 2.4, head["fingers_01"] + origin)
        limb("fingers_02", [(-0.003 + 0.044 * (size - 1), 0.007, 0.007), (0.004 + 0.044 * (size - 1), 0.0090, 0.0088), (0.036 * size, 0.0080, 0.0078), (0.045 * size, 0.0045, 0.0045)], palm, 8, 2.4, head["fingers_02"] + origin)
    limb("thumb_01", [(-0.012, 0.009, 0.009), (0.0, 0.0125, 0.012), (0.034, 0.0108, 0.0105), (0.040, 0.008, 0.008)], palm, 8)
    limb("thumb_02", [(-0.003, 0.008, 0.008), (0.004, 0.0105, 0.010), (0.028, 0.0092, 0.009), (0.036, 0.005, 0.005)], palm, 8)

    ball("upper_leg", 0.062)
    limb("upper_leg", [(-0.022, 0.030, 0.046, 0, 0.040), (-0.010, 0.044, 0.064, 0, 0.032), (0.030, 0.069, 0.082, 0, 0.014), (0.085, 0.084, 0.091, 0, 0.002), (0.19, 0.078, 0.084), (0.31, 0.061, 0.067), (0.376, 0.055, 0.059), (0.389, 0.046, 0.050)])
    ball("lower_leg", 0.052)
    limb("lower_leg", [(0.038, 0.042, 0.044), (0.051, 0.052, 0.055), (0.13, 0.057, 0.063, -0.007), (0.24, 0.061, 0.067, -0.005), (0.318, 0.074, 0.080), (0.350, 0.080, 0.086), (0.362, 0.077, 0.083), (0.356, 0.050, 0.055)])
    # The knee cap goes with the shin.
    shape.loft(head["lower_leg"] + FRONT * 0.034, FRONT, UP, [(0.0, 0.045, 0.054), (0.016, 0.040, 0.049), (0.028, 0.025, 0.032)], SHELL, "lower_leg" + end, 12, 2.4, side)
    ball("foot", 0.044)

    def sole(name, rings):  # (front, half width, bottom, top)
        middle = Vector((head["foot"].x, 0, 0))
        shape.loft(middle, FRONT, UP, [(front, width, (high - low) / 2, (high + low) / 2) for front, width, low, high in rings], SHELL, name + end, 14, 2.9, side)

    sole("foot", [(-0.080, 0.020, 0.030, 0.054), (-0.073, 0.035, 0.018, 0.071), (-0.052, 0.044, 0.004, 0.083), (-0.028, 0.048, 0, 0.087), (0.03, 0.051, 0, 0.078), (0.085, 0.056, 0, 0.063), (0.107, 0.055, 0.001, 0.057), (0.113, 0.049, 0.007, 0.050)])
    shape.loft(Vector((head["toes"].x, head["toes"].y, head["toes"].z)), LEFT, UP, [(-0.050, 0.018, 0.018), (-0.046, 0.0235, 0.0235), (0.046, 0.0235, 0.0235), (0.050, 0.018, 0.018)], JOINT, "toes" + end, 10, 2.0, side)
    sole("toes", [(0.123, 0.048, 0.007, 0.048), (0.128, 0.055, 0.001, 0.054), (0.158, 0.055, 0, 0.049), (0.188, 0.045, 0.002, 0.041), (0.203, 0.028, 0.009, 0.030)])


def sword():
    """In the axes of the socket weapon_r: Y along the blade, Z to the edge that cuts, the origin in the middle of the grip."""
    shape = Shape()
    along, edge = Vector((0, 1, 0)), Vector((0, 0, 1))
    zero = Vector((0, 0, 0))
    shape.loft(zero, along, edge, [(-0.082, 0.011, 0.013), (0.0, 0.0125, 0.0155), (0.082, 0.011, 0.013)], JOINT, "weapon_r", 8, 2.0)
    shape.loft(zero, along, edge, [(-0.112, 0.010, 0.012), (-0.104, 0.017, 0.021), (-0.090, 0.017, 0.021), (-0.082, 0.010, 0.013)], STEEL, "weapon_r", 8, 2.0)
    shape.loft(Vector((0, 0.092, 0)), edge, along, [(-0.088, 0.008, 0.006, 0.012), (-0.080, 0.011, 0.009, 0.010), (0.0, 0.014, 0.012), (0.080, 0.011, 0.009, 0.010), (0.088, 0.008, 0.006, 0.012)], STEEL, "weapon_r", 8, 2.6)
    blade_of(shape, ((0.098, 0.027, 0.0075), (0.55, 0.0245, 0.0065), (0.80, 0.0215, 0.0052), (0.885, 0.0135, 0.0035)), SWORD)
    return shape


def blade_of(shape, rings, end):
    """A blade with two edges: rings of (place, half width, half thickness), and the tip."""
    along, edge = Vector((0, 1, 0)), Vector((0, 0, 1))
    first, last = len(shape.points), 4 * (len(rings) - 1)
    for place, width, thick in rings:
        shape.points += [along * place + edge * width, along * place + LEFT * thick, along * place - edge * width, along * place - LEFT * thick]
    shape.points.append(along * end)
    faces = [[first + ring * 4 + i, first + ring * 4 + (i + 1) % 4, first + ring * 4 + 4 + (i + 1) % 4, first + ring * 4 + 4 + i] for ring in range(len(rings) - 1) for i in range(4)]
    faces += [[first + last + i, first + last + (i + 1) % 4, first + last + 4] for i in range(4)]
    faces.append([first + 3, first + 2, first + 1, first])
    shape.close(faces, STEEL)
