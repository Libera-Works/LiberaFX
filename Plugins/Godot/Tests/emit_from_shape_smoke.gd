extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Emit from Shape (#192, docs/design/shape-attribute.md): particles on a sphere of radius 1 of the Attribute Graph, from its
# surface (its Point Set) and from its inside (the formula of the emitter sphere; "solid" is the same sphere with a twist, whose
# inside comes from a Point Set with weights by volume); "text" is the points of a text (#116), "file" the three points of a
# file (#115), here only. emit-shape-*.lfxp: the node in the Spawn of
# CPU particles, followed by the emitter; gpu-emit-shape-*.lfxp: the shape at the Spawn step of GPU particles.
# emit-shape-*.node.txt: the particle system of that effect.
# The same fixtures and limits: Unreal Libera.Runtime.EmitFromShape, Unity LiberaEmitFromShapeVerification.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>. Needs a real RenderingDevice (not headless).


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	for shape in ["surface", "inside", "solid", "text"]:
		if not check_places("CPU " + shape, read_cpu("res://emit-shape-%s.lfxp" % shape), shape == "surface"):
			return
		if not check_places("GPU " + shape, await read_gpu("res://gpu-emit-shape-%s.lfxp" % shape), shape == "surface"):
			return
	if not check_file("CPU file", read_cpu("res://emit-shape-file.lfxp")):
		return
	if not check_file("GPU file", await read_gpu("res://gpu-emit-shape-file.lfxp")):
		return
	print("PASS: Emit from Shape on CPU and GPU particles")
	quit(0)


func play(path: String, gpu: bool) -> Variant:
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), "Fixture exists: " + path):
		return null
	if gpu:
		bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var played: int = player._play_package(bytes)
	if not check(played == 0, "Play %s: result %d, %s" % [path, played, player.get_gpu_error()]):
		return null
	return player


func read_cpu(path: String) -> Array[Vector3]:
	var places: Array[Vector3] = []
	var player: Variant = play(path, false)
	if player == null or not check(player._advance(1.0 / 60.0) == 0, "Advance"):
		return places
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles",
		FileAccess.get_file_as_string(path.replace(".lfxp", ".node.txt")).strip_edges())
	for i in values.size() / 10:
		places.append(Vector3(values[i * 10 + 1], values[i * 10 + 2], values[i * 10 + 3]))
	player.queue_free()
	return places


func read_gpu(path: String) -> Array[Vector3]:
	var places: Array[Vector3] = []
	var player: Variant = play(path, true)
	if player == null:
		return places
	for _frame in 10:
		await process_frame
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "GPU particle readback: " + str(read.get("error", ""))):
		return places
	var state: PackedFloat32Array = read["state"]
	var state_bytes := state.to_byte_array()
	for index in int(read["capacity"]):
		if GpuParticles.alive(state_bytes, index):
			places.append(GpuParticles.position(state_bytes, index))
	player.queue_free()
	return places


# A place on the surface has the radius of the sphere (its flat faces lie a little inside); the inside is filled evenly, so
# about a third of the places are nearer to the middle than 0.7.
func check_places(label: String, places: Array[Vector3], surface: bool) -> bool:
	var inner := 0
	var smallest := 1e9
	var largest := 0.0
	var middle := Vector3.ZERO
	for place in places:
		smallest = minf(smallest, place.length())
		largest = maxf(largest, place.length())
		inner += 1 if place.length() < 0.7 else 0
		middle += place / places.size()
	print("OBS: ", label, ": ", places.size(), " particles, radius ", smallest, " .. ", largest, ", inner ", inner, ", middle ", middle)
	if not check(places.size() >= 64, label + ": enough particles"):
		return false
	if not check(largest < (1.05 if label.ends_with("text") else 1.01), label + ": every particle is in the sphere"):
		return false
	if not check(middle.length() < 0.35, label + ": the particles are all around"):
		return false
	if label.ends_with("text"):
		return check_word(label, places)
	if surface:
		return check(smallest > 0.94, label + ": every particle is on the surface")
	return check(inner > places.size() / 8 and inner < places.size() * 5 / 8, label + ": the inside is filled")


# The points of a text (#116): flat, upright, as wide as the word.
func check_word(label: String, places: Array[Vector3]) -> bool:
	var low := places[0]
	var high := places[0]
	for place in places:
		low = low.min(place)
		high = high.max(place)
	return check(low.x < -0.7 and high.x > 0.7 and low.y > -0.2 and high.y < 0.2 and low.z > -0.002 and high.z < 0.002,
		"%s: the particles stand on the word (x %s .. %s, y %s .. %s, z %s .. %s)" % [label, low.x, high.x, low.y, high.y, low.z, high.z])


# The points of a file (#115), baked by the editor: the particles stand on all three places and nowhere else. Right, up and
# front in metres, as the effect has them; the file has centimetres and other axes (Tests/EmitShapeTests.Fixtures.cs).
func check_file(label: String, places: Array[Vector3]) -> bool:
	var points: Array[Vector3] = [Vector3(0, 0, 0.5), Vector3(0.5, 0, 0), Vector3(0, 0.8, 0)]
	var found := [0, 0, 0]
	for place in places:
		for i in points.size():
			found[i] += 1 if place.distance_to(points[i]) < 0.005 else 0
	print("OBS: ", label, ": ", places.size(), " particles, on the three points ", found)
	return check(places.size() >= 64 and found.min() > 0 and found[0] + found[1] + found[2] == places.size(),
		"%s: %d particles, on the three points %s" % [label, places.size(), found])


func check(condition: bool, label: String) -> bool:
	if not condition:
		print("FAIL: ", label) # push_error goes to the error file only
		push_error(label)
		quit(1)
	return condition
