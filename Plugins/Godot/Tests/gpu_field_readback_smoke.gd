extends SceneTree

# GPU particles as World Field sources (#82 W8-5) in Godot: a GPU-only effect tagged Ki.Spark at
# x = 2 keeps four GPU particles at its origin; the Crystal (CPU, origin) collects Ki within 4.5.
# The GPU reduces its particles to coarse cells and downloads the table asynchronously, so a few
# frames later the Crystal counts one point about 2 away. Same expectations as Unreal's
# Libera.Runtime.GpuFieldReadback. Fixtures: dotnet run --project Tests -- --world-field-fixtures
# <dir>; copy crystal-plain.lfxp, gpu-ki.lfxp and gpu-field.txt next to this script.
# Requires LIBERAFX_GODOT_TEST_HOOKS.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var lines := FileAccess.get_file_as_string("res://gpu-field.txt").strip_edges().split("\n")
	if not check(lines.size() == 2, "Two GPU Field fixtures"):
		return
	var players: Array = []
	var crystal_system := ""
	for i in 2:
		var parts := lines[i].strip_edges().split(" ", false)
		var bytes := FileAccess.get_file_as_bytes("res://" + parts[1])
		if not check(parts.size() == 3 and not bytes.is_empty(), "Fixture " + parts[0] + " exists"):
			return
		if i == 0:
			crystal_system = parts[2]
		# Root GPU particles need a manually ended root, as on Unreal.
		bytes[28] = 0
		var holder := Node3D.new()
		# The fixtures place their systems through Owner Matrix -> Draw Matrix (#92).
		holder.position = Vector3(2.0 * i, 0, 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if not check(player._play_package(bytes) == 0, "Play " + parts[0] + ": " + player.get_gpu_error()):
			return
		players.append(player)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(1, 0, 10)
	camera.make_current()
	var seen_at := -1
	var ki: Array = []
	for step in 60:
		await process_frame
		var values: PackedFloat64Array = players[0].call("_test_read_cpu_particles", crystal_system)
		if values.size() >= 10:
			ki = [values[4], values[5], values[6], values[7]]
			if ki[3] >= 1:
				seen_at = step
				break
	for player in players:
		if not check(player.get_gpu_error() == "", "No GPU error: " + player.get_gpu_error()):
			return
	print("OBS: Crystal Ki ", ki, " after ", seen_at, " frames")
	if not check(seen_at >= 0, "The Crystal collects the GPU particles through readback"):
		return
	if not check(seen_at >= 2, "The readback arrives a few frames late, not at once"):
		return
	if not check(absf(ki[3] - 1) < 1e-6, "Four particles at one origin reduce to one point"):
		return
	if not check(absf(ki[2] - 2) < 0.01, "The point is about 2 away"):
		return
	if not check(absf(ki[1] - 1) < 1e-6, "It is inside"):
		return
	if not await placed_effect():
		return
	if not await placed_fluids():
		return
	print("PASS: Godot GPU particles reach the World Field through asynchronous readback like Unreal")
	quit(0)


# #377: a placed effect's GPU particles are that effect's. The outer Crystal leaves out its own effect and still counts them, and the
# placed Particle Field over them (its box at the placed effect) blows the Mote beside them away: 1 particle, 2 m away, stays.
func placed_effect() -> bool:
	var parts := FileAccess.get_file_as_string("res://gpu-field-placed.txt").strip_edges().split(" ", false)
	if not check(parts.size() == 6, "One fixture with a placed effect"):
		return false
	var bytes := FileAccess.get_file_as_bytes("res://" + parts[1])
	bytes[28] = 0
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(bytes) == 0, "Play the placed effect: " + player.get_gpu_error()):
		return false
	var values := PackedFloat64Array()
	for step in 120:
		await process_frame
		values = player.call("_test_read_cpu_particles", parts[2])
		if values.size() >= 10 and values[7] == 1 and absf(values[6] - 2) < 0.01:
			break
	if not check(player.get_gpu_error() == "", "No GPU error in the placed effect: " + player.get_gpu_error()):
		return false
	print("OBS: placed effect seen from outside ", values.slice(4, 8))
	return check(values.size() >= 10 and values[7] == 1 and absf(values[6] - 2) < 0.01,
			"The placed effect's GPU points and Particle Field are its own: count 1 at 2 m, got " + str(values.slice(4, 8)))


# #377: Outside, a particle of the parent, counts the two fluids of an effect placed 50 m away. The GPU particles of an effect
# placed 2 m from the Crystal read Zone, a Field of their own effect, and step 1 m aside: the Crystal finds them 3 m away.
func placed_fluids() -> bool:
	var parts := FileAccess.get_file_as_string("res://fluid-field-placed.txt").strip_edges().split(" ", false)
	if not check(parts.size() == 5, "One fixture with placed fluids"):
		return false
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + parts[1])) == 0, "Play the placed fluids: " + player.get_gpu_error()):
		return false
	var crystal := PackedFloat64Array()
	var outside := PackedFloat64Array()
	for step in 180:
		await process_frame
		crystal = player.call("_test_read_cpu_particles", parts[2])
		outside = player.call("_test_read_cpu_particles", parts[3])
		if crystal.size() >= 10 and outside.size() >= 10 and crystal[7] == 1 and absf(crystal[6] - 3) < 0.01 and outside[7] == 2:
			break
	if not check(player.get_gpu_error() == "", "No GPU error in the placed fluids: " + player.get_gpu_error()):
		return false
	print("OBS: placed GPU reader seen from the Crystal ", crystal.slice(4, 8), ", placed fluids from Outside ", outside.slice(4, 8))
	return check(crystal.size() >= 10 and crystal[7] == 1 and absf(crystal[6] - 3) < 0.01,
			"Placed GPU particles read their own effect's Zone: count 1 at 3 m, got " + str(crystal.slice(4, 8))) and check(
			outside.size() >= 10 and outside[7] == 2, "A placed effect's fluids are its own and stand where it is: count 2, got " + str(outside.slice(4, 8)))


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		print("FAIL: " + message)
		quit(1)
	return condition
