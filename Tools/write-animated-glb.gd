extends SceneTree

# Writes WavingStrip.glb (Tests/Fixtures/VertexAnimation), an animated .glb as Godot's own glTF writer saves a scene with an
# AnimationPlayer: a strip of six plates, each hinged to the one before, through which a wave runs. So the reader is tested with a
# file that a real tool wrote, with parents that move their children. It lies along -Z, Y is up, and it is 0.3 m long.
# Usage, in any project: godot --headless --path <project> --script <this file> -- <folder of the .glb>

const FILE := "WavingStrip.glb"
const SECONDS := 0.5
const KEYS := 12
const PLATES := 6
const LENGTH := 0.05
const HALF_WIDTH := 0.03


func _initialize() -> void:
	var strip := Node3D.new()
	strip.name = "WavingStrip"
	root.add_child(strip)
	var wave := Animation.new()
	wave.length = SECONDS
	wave.loop_mode = Animation.LOOP_LINEAR
	var parent: Node3D = strip
	for index in PLATES:
		var plate := MeshInstance3D.new()
		plate.name = "Plate%d" % index
		plate.mesh = plate_mesh(index)
		plate.position = Vector3(0.0, 0.0, 0.0 if index == 0 else -LENGTH)
		parent.add_child(plate)
		plate.owner = strip
		var turn := wave.add_track(Animation.TYPE_ROTATION_3D)
		wave.track_set_path(turn, strip.get_path_to(plate))
		for key in KEYS + 1:
			var angle := deg_to_rad(4.0 + 4.0 * index) * sin(TAU * key / KEYS - index)
			wave.rotation_track_insert_key(turn, SECONDS * key / KEYS, Quaternion(Vector3.RIGHT, angle))
		parent = plate
	var library := AnimationLibrary.new()
	library.add_animation("Wave", wave)
	var player := AnimationPlayer.new()
	strip.add_child(player)
	player.owner = strip
	player.add_animation_library("", library)

	var state := GLTFState.new()
	var document := GLTFDocument.new()
	var error := document.append_from_scene(strip, state)
	if error == OK:
		error = document.write_to_filesystem(state, OS.get_cmdline_user_args()[0].path_join(FILE))
	print(FILE, ": ", error_string(error))
	quit(0 if error == OK else 1)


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
