extends SceneTree

# Writes two animated .glb files (Tests/Fixtures/VertexAnimation) as Godot's own glTF writer saves a scene with an AnimationPlayer, so
# the reader is tested with files that a real tool wrote. WavingStrip.glb: a strip of six plates, each hinged to the one before, through
# which a wave runs. BonesStrip.glb: the same strip as one mesh with a bone at every hinge, so both have to stand in the same places.
# The strip lies along -Z, Y is up, and it is 0.3 m long.
# Usage, in any project: godot --headless --path <project> --script <this file> -- <folder of the .glb files>

const SECONDS := 0.5
const KEYS := 12
const PLATES := 6
const LENGTH := 0.05
const HALF_WIDTH := 0.03


func _initialize() -> void:
	var error := write(plates())
	if error == OK:
		error = write(bones())
	quit(0 if error == OK else 1)


func plates() -> Node3D:
	var strip := Node3D.new()
	strip.name = "WavingStrip"
	var paths: Array[NodePath] = []
	var parent: Node3D = strip
	for index in PLATES:
		var plate := MeshInstance3D.new()
		plate.name = "Plate%d" % index
		plate.mesh = plate_mesh(index)
		plate.position = Vector3(0.0, 0.0, 0.0 if index == 0 else -LENGTH)
		parent.add_child(plate)
		plate.owner = strip
		paths.append(strip.get_path_to(plate))
		parent = plate
	wave(strip, paths)
	return strip


# Every row of corners lies on a hinge and is held by the bones on both sides of it, half by each.
func bones() -> Node3D:
	var strip := Node3D.new()
	strip.name = "BonesStrip"
	var skeleton := Skeleton3D.new()
	skeleton.name = "Skeleton"
	strip.add_child(skeleton)
	skeleton.owner = strip
	var paths: Array[NodePath] = []
	for index in PLATES:
		skeleton.add_bone("Bone%d" % index)
		skeleton.set_bone_parent(index, index - 1)
		skeleton.set_bone_rest(index, Transform3D(Basis.IDENTITY, Vector3(0.0, 0.0, 0.0 if index == 0 else -LENGTH)))
		paths.append(NodePath("Skeleton:Bone%d" % index))
	skeleton.reset_bone_poses()
	var corners := PackedVector3Array()
	var normals := PackedVector3Array()
	var uvs := PackedVector2Array()
	var joints := PackedInt32Array()
	var weights := PackedFloat32Array()
	var indices := PackedInt32Array()
	for row in PLATES + 1:
		for side: float in [-1.0, 1.0]:
			corners.append(Vector3(side * HALF_WIDTH, 0.0, -LENGTH * row))
			normals.append(Vector3.UP)
			uvs.append(Vector2(0.5 + 0.5 * side, float(row) / PLATES))
			joints.append_array([maxi(row - 1, 0), mini(row, PLATES - 1), 0, 0])
			weights.append_array([0.5, 0.5, 0.0, 0.0])
		if row > 0:
			var first := row * 2 - 2
			indices.append_array([first, first + 3, first + 1, first, first + 2, first + 3])
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = corners
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_BONES] = joints
	arrays[Mesh.ARRAY_WEIGHTS] = weights
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var body := MeshInstance3D.new()
	body.name = "Strip"
	body.mesh = mesh
	skeleton.add_child(body)
	body.owner = strip
	body.skin = skeleton.create_skin_from_rest_transforms()
	body.skeleton = NodePath("..")
	wave(strip, paths)
	return strip


func wave(strip: Node3D, paths: Array[NodePath]) -> void:
	root.add_child(strip)
	var motion := Animation.new()
	motion.length = SECONDS
	motion.loop_mode = Animation.LOOP_LINEAR
	for index in PLATES:
		var turn := motion.add_track(Animation.TYPE_ROTATION_3D)
		motion.track_set_path(turn, paths[index])
		for key in KEYS + 1:
			var angle := deg_to_rad(4.0 + 4.0 * index) * sin(TAU * key / KEYS - index)
			motion.rotation_track_insert_key(turn, SECONDS * key / KEYS, Quaternion(Vector3.RIGHT, angle))
	var library := AnimationLibrary.new()
	library.add_animation("Wave", motion)
	var player := AnimationPlayer.new()
	strip.add_child(player)
	player.owner = strip
	player.add_animation_library("", library)


func write(strip: Node3D) -> Error:
	var state := GLTFState.new()
	var document := GLTFDocument.new()
	var file := strip.name + ".glb"
	var error := document.append_from_scene(strip, state)
	if error == OK:
		error = document.write_to_filesystem(state, OS.get_cmdline_user_args()[0].path_join(file))
	print(file, ": ", error_string(error))
	return error


# U runs across the strip, V along the whole of it.
func plate_mesh(index: int) -> ArrayMesh:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(-HALF_WIDTH, 0.0, 0.0), Vector3(HALF_WIDTH, 0.0, 0.0),
		Vector3(HALF_WIDTH, 0.0, -LENGTH), Vector3(-HALF_WIDTH, 0.0, -LENGTH)])
	arrays[Mesh.ARRAY_NORMAL] = PackedVector3Array([Vector3.UP, Vector3.UP, Vector3.UP, Vector3.UP])
	var from := float(index) / PLATES
	var to := float(index + 1) / PLATES
	arrays[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2(0.0, from), Vector2(1.0, from), Vector2(1.0, to), Vector2(0.0, to)])
	arrays[Mesh.ARRAY_INDEX] = PackedInt32Array([0, 2, 1, 0, 3, 2])
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh
