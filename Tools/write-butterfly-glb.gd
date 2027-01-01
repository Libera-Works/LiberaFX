extends SceneTree

# Writes Butterfly.glb, the model of the sample CpuButterflies: a body, an abdomen and four wings, as Godot's own glTF writer saves
# a scene with an AnimationPlayer. The shape is made here and holds nothing from anywhere else. It looks along +Z, Y is up, and it
# is 0.3 m wide.
#
# The animation is three rounds of flight, each of another length: beats that lift the body, beats that carry it on after a turn,
# and a glide with the wings held in a V. Within a beat the wings go as long down as up. The body pitches with them: nearly level
# while they sweep down, steep with the head up while they come up again. The stroke down throws the body up, so it is highest just
# before the middle of the way up. The way through the air is not in the file: the sample's Update makes it from the same rounds
# (the sample CpuButterflies).
# Usage, in any project: godot --headless --path <project> --script <this file> -- <folder of the .glb>

# The speed, in one place. The curves in the Update of the sample CpuButterflies have the same numbers.
const BEATS := 10.5 # a second: measured butterflies of this size beat 9 to 12 times in forward flight
const GLIDING := 1.3 # times the length of the glides below

# Each round, in beats: for every beat that lifts how long it is, how high and how deep the wings go (degrees); the same for every
# beat after the turn; and how long it glides. The sample and VertexAnimationTests.Package.cs have the same lengths.
const ROUNDS := [
	[[[1.05, 80, -46], [0.95, 74, -39], [1.1, 84, -49], [0.9, 72, -37], [1.0, 80, -44]], [[1.0, 84, -51], [1.15, 80, -42], [0.95, 74, -36]], 4.5],
	[[[0.95, 80, -42], [1.1, 84, -49], [1.0, 78, -45], [0.9, 72, -39]], [[0.9, 80, -46], [1.05, 84, -51], [1.2, 78, -41], [0.95, 72, -34]], 3.0],
	[[[1.1, 80, -48], [0.9, 74, -37], [1.0, 80, -46], [0.95, 76, -41], [1.15, 84, -51], [0.9, 72, -39]], [[1.05, 84, -51], [1.2, 78, -39]], 6.5],
]
const GLIDE := 28.0 # degrees: the V
const DOWN := 0.5 # of a beat: the wings go down
const READY := 0.6 # beats in which the wings rise at the end of a glide
const PITCH := [Vector2(30, 27), Vector2(34, 30)] # degrees, head up: the middle and the swing, in beats that lift and after the turn
const PITCH_GLIDE := 8.0
const UNEQUAL := [0.0, 5.0, -4.0, 3.0, -6.0] # degrees: the right wing against the left one, beat by beat
const RATE := 120 # keys a second

# Points in beats: where the wings turn round (time, angle, the right wing more), and the pitch (time, middle, swing).
var turns: Array[Vector3] = []
var pitches: Array[Vector3] = []


func _initialize() -> void:
	var length := plan() / BEATS
	var butterfly := Node3D.new()
	butterfly.name = "Butterfly"
	root.add_child(butterfly)
	var flight := Node3D.new()
	flight.name = "Flight"
	butterfly.add_child(flight)
	flight.owner = butterfly
	part(flight, "Body", spindle([[-0.012, 0.004], [0.004, 0.009], [0.024, 0.011], [0.04, 0.007], [0.05, 0.009], [0.06, 0.007], [0.068, 0.001]]), butterfly)
	part(flight, "Abdomen", spindle([[-0.078, 0.001], [-0.06, 0.006], [-0.03, 0.008], [0.0, 0.005]]), butterfly)
	for side in [1.0, -1.0]:
		var title := "Right" if side > 0.0 else "Left"
		part(flight, title + "Front", wing(side, FRONT, Vector2(0.004, 0.03)), butterfly)
		part(flight, title + "Hind", wing(side, HIND, Vector2(0.004, 0.006)), butterfly)

	var fly := Animation.new()
	fly.length = length
	fly.loop_mode = Animation.LOOP_LINEAR
	var keys := roundi(length * RATE)
	turned(fly, "Flight", keys, func(time: float) -> Quaternion: return Quaternion(Vector3.RIGHT, deg_to_rad(-pitch(time * BEATS))))
	var way := fly.add_track(Animation.TYPE_POSITION_3D)
	fly.track_set_path(way, NodePath("Flight"))
	for key in keys + 1:
		fly.position_track_insert_key(way, length * key / keys, Vector3(0.0, 0.02 * slope(length * key / keys * BEATS + 0.07), 0.0))
	turned(fly, "Flight/Abdomen", keys, func(time: float) -> Quaternion: return Quaternion(Vector3.RIGHT, deg_to_rad(0.45 * (pitch(time * BEATS - 0.14) - PITCH_GLIDE) - 6.0)))
	for side in [1.0, -1.0]:
		var title := "Right" if side > 0.0 else "Left"
		turned(fly, "Flight/%sFront" % title, keys, func(time: float) -> Quaternion: return stroke(side, angle(time * BEATS, side), slope(time * BEATS)))
		turned(fly, "Flight/%sHind" % title, keys, func(time: float) -> Quaternion: return stroke(side, angle(time * BEATS - 0.022, side) * 0.96, slope(time * BEATS - 0.022)))
	var library := AnimationLibrary.new()
	library.add_animation("Fly", fly)
	var player := AnimationPlayer.new()
	butterfly.add_child(player)
	player.owner = butterfly
	player.add_animation_library("", library)

	var state := GLTFState.new()
	var document := GLTFDocument.new()
	var error := document.append_from_scene(butterfly, state)
	if error == OK:
		error = document.write_to_filesystem(state, OS.get_cmdline_user_args()[0].path_join("Butterfly.glb"))
	print("Butterfly.glb: ", error_string(error), ", ", length, " s")
	quit(0 if error == OK else 1)


# Fills the points and gives the length of the animation in beats.
func plan() -> float:
	var time := 0.0
	for round in ROUNDS:
		var beat := 0 # every round begins alike, so that any of them may follow any other
		for half in 2:
			pitches.append(Vector3(time + 0.3, PITCH[half].x, PITCH[half].y))
			for wings in round[half]:
				turns.append(Vector3(time, wings[1], UNEQUAL[beat % UNEQUAL.size()]))
				turns.append(Vector3(time + wings[0] * DOWN, wings[2], UNEQUAL[(beat + 2) % UNEQUAL.size()] * 1.5))
				time += wings[0]
				beat += 1
			pitches.append(Vector3(time - 0.3, PITCH[half].x, PITCH[half].y))
		turns.append(Vector3(time, GLIDE, 0.0))
		pitches.append(Vector3(time + 0.8, PITCH_GLIDE, PITCH[1].y))
		time += round[2] * GLIDING
		turns.append(Vector3(time - READY, GLIDE, 0.0))
		pitches.append(Vector3(time - READY, PITCH_GLIDE, PITCH[0].y))
	return time


# The value at a time between points that have their time in x; between two of them half a wave. After the last one comes the first.
func between(points: Array[Vector3], time: float) -> Vector3:
	var length := turns[-1].x + READY
	time = fposmod(time - points[0].x, length) + points[0].x
	for index in points.size():
		var next := points[index + 1] if index + 1 < points.size() else points[0] + Vector3(length, 0.0, 0.0)
		if time <= next.x:
			return points[index].lerp(next, 0.5 - 0.5 * cos(PI * (time - points[index].x) / (next.x - points[index].x)))
	return points[0]


# The angle of the wings over the horizon; with a side the wing of that side.
func angle(time: float, side := 0.0) -> float:
	var now := between(turns, time)
	return now.y + 0.5 * side * now.z


# How fast the wings go down or up: about -1 to 1 in a beat.
func slope(time: float) -> float:
	return clampf((angle(time + 0.02) - angle(time - 0.02)) / 0.04 / 420.0, -1.15, 1.15)


# How far the head is up, in degrees.
func pitch(time: float) -> float:
	var now := between(pitches, time)
	return now.y + now.z * slope(time - 0.03)


# A wing goes round the body, and its front edge leads: low on the way down, high on the way up.
func stroke(side: float, degrees: float, speed: float) -> Quaternion:
	return Quaternion(Vector3.BACK, deg_to_rad(degrees) * side) * Quaternion(Vector3.RIGHT, deg_to_rad(-10.0 * speed))


func turned(animation: Animation, path: String, keys: int, pose: Callable) -> void:
	var track := animation.add_track(Animation.TYPE_ROTATION_3D)
	animation.track_set_path(track, NodePath(path))
	for key in keys + 1:
		animation.rotation_track_insert_key(track, animation.length * key / keys, pose.call(animation.length * key / keys))


func part(parent: Node3D, title: String, mesh: ArrayMesh, owner: Node3D) -> void:
	var node := MeshInstance3D.new()
	node.name = title
	node.mesh = mesh
	parent.add_child(node)
	node.owner = owner


func surface(places: PackedVector3Array, normals: PackedVector3Array, uvs: PackedVector2Array, indices: PackedInt32Array) -> ArrayMesh:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = places
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


# A thin body along Z from rings (z, radius). Its U is 0, the dark end of the wings' colours.
func spindle(rings: Array) -> ArrayMesh:
	const SIDES := 6
	var places := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	for ring in rings.size():
		for side in SIDES:
			var out := Vector3(cos(TAU * side / SIDES), sin(TAU * side / SIDES), 0.0)
			places.append(out * rings[ring][1] + Vector3(0.0, 0.0, rings[ring][0]))
			normals.append(out)
			uvs.append(Vector2(0.0, float(ring) / (rings.size() - 1)))
			if ring + 1 < rings.size():
				var a := ring * SIDES + side
				var b := ring * SIDES + (side + 1) % SIDES
				indices.append_array([a, a + SIDES, b, b, a + SIDES, b + SIDES])
	return surface(places, normals, uvs, indices)


# The outlines (x, z) of the right wings from the body outwards and back.
const FRONT := [[0.006, 0.046], [0.05, 0.088], [0.1, 0.112], [0.14, 0.114], [0.151, 0.096], [0.143, 0.062], [0.122, 0.028], [0.098, 0.004], [0.05, 0.002], [0.006, 0.012]]
const HIND := [[0.006, 0.02], [0.05, 0.014], [0.1, 0.008], [0.114, -0.018], [0.112, -0.055], [0.09, -0.083], [0.062, -0.09], [0.035, -0.068], [0.006, -0.018]]


# U is the distance from the body, V goes from back to front. The hind wing lies a little lower.
func wing(side: float, outline: Array, hinge: Vector2) -> ArrayMesh:
	var low := -0.0015 if outline == HIND else 0.0
	var places := PackedVector3Array([Vector3(side * hinge.x, low, hinge.y)])
	var normals := PackedVector3Array([Vector3.UP])
	var uvs := PackedVector2Array([Vector2(0.04, 0.5)])
	var indices := PackedInt32Array()
	for index in outline.size():
		var point := Vector3(side * outline[index][0], low, outline[index][1])
		places.append(point)
		normals.append(Vector3.UP)
		uvs.append(Vector2(point.distance_to(Vector3(side * 0.004, low, 0.012)) / 0.18, (point.z + 0.09) / 0.204))
		if index > 0:
			indices.append_array([0, index + 1, index] if side > 0.0 else [0, index, index + 1])
	return surface(places, normals, uvs, indices)
