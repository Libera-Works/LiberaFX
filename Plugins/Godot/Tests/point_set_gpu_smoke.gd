extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Point Sets on GPU particles (#103), same expectations as Unreal's Libera.Runtime.PointSetGpu:
# 64 GPU particles spawn on the procedural unit Sphere of the Attribute Graph and write
# Color = (Normal, triangle count). Fixtures: CommentImageSmokeTests --point-set-fixtures <dir>;
# copy gpu-point-set.lfxp, gpu-point-set-weighted.lfxp (Point Set Weight: upper half only) and gpu-point-set-curve.lfxp
# (#105: a closed Procedural Spline of radius 2 in the XZ plane, Color = (Tangent.x, Tangent.z, global u, length)) and
# gpu-point-set-attributes.lfxp (#106: Point Attributes colour the Sphere (noise, noise, 1, 1); Color = the point's colour)
# next to this script. #244: gpu-point-set-library-soft.lfxp is bound to gpu-point-set-library.lfxpts and then to
# gpu-point-set-library-small.lfxpts (a sphere of radius 0.5 from another library: the swap). Needs a real RenderingDevice.

enum Mode { SPHERE, WEIGHTED, CURVE, ATTRIBUTES }


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not await run_fixture("gpu-point-set.lfxp", Mode.SPHERE):
		return
	if not await run_fixture("gpu-point-set-weighted.lfxp", Mode.WEIGHTED):
		return
	if not await run_fixture("gpu-point-set-curve.lfxp", Mode.CURVE):
		return
	# #116: the same circle as the second of three curves in one set, named by number 4.
	if not await run_fixture("gpu-point-set-curves.lfxp", Mode.CURVE):
		return
	if not await run_fixture("gpu-point-set-attributes.lfxp", Mode.ATTRIBUTES):
		return
	# #215/#244: the same Sphere from a Point Set library, hard (in the package) and soft (gpu-point-set-library.lfxpts
	# loaded as a LiberaLibraryResource with ResourceLoader.load_threaded_request and bound to the package's slot).
	# Soft first: a playing hard effect's package holds the same content (content-addressed), which a soft reader finds.
	if not await run_fixture("gpu-point-set-library-soft.lfxp", Mode.SPHERE, "gpu-point-set-library.lfxpts"):
		return
	# #244 swap: another library of the same output (a sphere of radius 0.5) bound to the same slot.
	if not await run_fixture("gpu-point-set-library-soft.lfxp", Mode.SPHERE, "gpu-point-set-library-small.lfxpts", 0.5):
		return
	if not await run_fixture("gpu-point-set-library.lfxp", Mode.SPHERE):
		return
	print("PASS: Godot GPU Point Sets match Unreal")
	quit(0)


func run_fixture(file: String, mode: Mode, soft := "", scale := 1.0) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	if not check(not bytes.is_empty(), "Fixture exists"):
		return false
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var library: Resource = null
	if not soft.is_empty():
		var waiting: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(waiting)
		var refused: int = waiting._play_package(bytes)
		var why: String = waiting.get_gpu_error()
		waiting.queue_free()
		# (The swap run comes after the first soft run, whose library stays registered in the resource cache.)
		if scale == 1.0 and not check(refused == 7, "Waits for its soft library (NOT_READY): " + str(refused)):
			return false
		if scale == 1.0 and not check(why.contains("'Shapes' (") and why.contains("output 'Sphere'"), "The wait names the library: " + why):
			return false
		var path := "res://" + soft
		if not check(ResourceLoader.load_threaded_request(path) == OK, "Library load requested"):
			return false
		while ResourceLoader.load_threaded_get_status(path) == ResourceLoader.THREAD_LOAD_IN_PROGRESS:
			await process_frame
		library = ResourceLoader.load_threaded_get(path)
		if not check(library != null and library.get_class() == "LiberaLibraryResource" and library.is_registered(),
				"Library loaded and registered"):
			return false
		if not check(library.fit_error(bytes, 0).is_empty(), "The library fits the slot: " + library.fit_error(bytes, 0)):
			return false
		bytes = library.bind_to(bytes, 0)
		if not check(not bytes.is_empty(), "Bound to the slot"):
			return false
	var holder := Node3D.new()
	root.add_child(holder)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return false
	# 500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 30:
		await process_frame
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(gpu.get("result", -1) == 0, "GPU particle readback: " + str(gpu.get("error", ""))):
		return false
	var state: PackedFloat32Array = gpu["state"]
	var state_bytes := state.to_byte_array()
	var alive := 0
	var on_sphere := 0
	var outward := 0
	var triangles := 0
	var lowest := 1e9
	var highest := -1e9
	var coloured := 0
	var reddest := -1e9
	var palest := 1e9
	var on_curve := 0
	var round_tangent := 0
	var curve_u := 0
	var curve_length := 0
	var quadrants := [0, 0, 0, 0]
	# The uniform pick spreads the 64 of the burst at global u = k / 64, one particle a slot.
	var spread := []
	spread.resize(64)
	spread.fill(0)
	for index in int(gpu["capacity"]):
		if not GpuParticles.alive(state_bytes, index):
			continue
		alive += 1
		var position := GpuParticles.position(state_bytes, index)
		var gpu_color := GpuParticles.color(state_bytes, index)
		var normal := Vector3(gpu_color.x, gpu_color.y, gpu_color.z)
		if mode == Mode.CURVE:
			var ring := sqrt(position.x * position.x + position.z * position.z)
			if absf(ring - 2.0) < 0.03 and absf(position.y) < 1e-3:
				on_curve += 1
			if absf(gpu_color.x * position.x + gpu_color.y * position.z) < 0.1 					and absf(gpu_color.x * gpu_color.x + gpu_color.y * gpu_color.y - 1.0) < 1e-3:
				round_tangent += 1
			var angle := fposmod(atan2(position.z, position.x) / TAU, 1.0)
			var around := absf(angle - gpu_color.z)
			if minf(around, 1.0 - around) < 0.01:
				curve_u += 1
			if absf(gpu_color.w - gpu_color.z * 12.5118885) < 0.01:
				curve_length += 1
			quadrants[(0 if position.x >= 0 else 1) + (0 if position.z >= 0 else 2)] += 1
			var slot: float = gpu_color.z * 64.0
			var nearest := roundi(slot)
			if absf(slot - nearest) < 0.02 and nearest >= 0:
				spread[nearest % 64] += 1
			if alive == 1:
				print("OBS: particle ", position, ", color ", gpu_color)
			continue
		if mode == Mode.ATTRIBUTES:
			var red: float = gpu_color.x
			if red >= -1e-4 and red <= 1.0001 and absf(red - gpu_color.y) < 1e-4 					and absf(gpu_color.z - 1.0) < 1e-4 and absf(gpu_color.w - 1.0) < 1e-4:
				coloured += 1
			reddest = maxf(reddest, red)
			palest = minf(palest, red)
			if position.length() > 0.95 and position.length() < 1.001:
				on_sphere += 1
			if alive == 1:
				print("OBS: particle ", position, ", color ", gpu_color)
			continue
		var radius := position.length() / scale
		if radius > 0.95 and radius < 1.001:
			on_sphere += 1
		if absf(normal.length() - 1.0) < 1e-3 and position.dot(normal) > 0.9 * radius * scale:
			outward += 1
		if gpu_color.w > 100:
			triangles += 1
		lowest = minf(lowest, position.y)
		highest = maxf(highest, position.y)
		if alive == 1:
			print("OBS: particle ", position, ", normal ", normal, ", triangles ", gpu_color.w)
	if not check(alive == 64, "Every particle is alive"):
		return false
	if mode == Mode.CURVE:
		print("OBS: on curve ", on_curve, ", tangent ", round_tangent, ", u ", curve_u, ", length ", curve_length, ", quadrants ", quadrants)
		if not check(on_curve == 64, "Every particle lies on the circle"):
			return false
		if not check(round_tangent == 64, "Every tangent runs round the circle"):
			return false
		if not check(curve_u == 64, "Global u follows the angle"):
			return false
		if not check(curve_length == 64, "Length = global u x curve length"):
			return false
		if not check(quadrants.min() >= 4, "Particles go round the circle"):
			return false
		if not check(spread.count(1) == 64, "The uniform pick puts one particle at every k / 64"):
			return false
	elif mode == Mode.ATTRIBUTES:
		print("OBS: on sphere ", on_sphere, ", coloured ", coloured, ", red ", palest, " .. ", reddest)
		if not check(on_sphere == 64, "Every particle lies on the unit Sphere"):
			return false
		if not check(coloured == 64, "Every particle has the Point Attributes colour (noise, noise, 1, 1)"):
			return false
		if not check(reddest - palest > 0.1, "The noise colour varies over the Sphere"):
			return false
	else:
		print("OBS: alive ", alive, ", on sphere ", on_sphere, ", outward ", outward, ", y ", lowest, " .. ", highest)
		if not check_sphere(on_sphere, outward, triangles, lowest / scale, highest / scale, mode):
			return false
	player.stop()
	holder.queue_free()
	camera.queue_free()
	await process_frame
	return true


func check_sphere(on_sphere: int, outward: int, triangles: int, lowest: float, highest: float, mode: Mode) -> bool:
	if not check(on_sphere == 64, "Every particle lies on the unit Sphere"):
		return false
	if not check(outward == 64, "Every normal is unit length and points outward"):
		return false
	if not check(triangles == 64, "Point Set Info counts the Sphere's triangles"):
		return false
	if mode == Mode.WEIGHTED:
		# Point Set Weight (Position.y masked at 0.01): only the upper half emits.
		if not check(lowest >= -1e-3 and highest > 0.3, "Weighted particles stay on the upper half"):
			return false
	elif not check(lowest < -0.3 and highest > 0.3, "Particles spread over the Sphere"):
		return false
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
