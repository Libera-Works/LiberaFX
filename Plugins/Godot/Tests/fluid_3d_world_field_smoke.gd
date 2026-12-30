extends "res://fluid_2d_gpu_smoke.gd"

# #191: a Fluid 3D pulled towards +x by its pushing Field (Pull, the Core attractor), in a World Field frame
# over 4096 words: Crowd's 1500 still CPU particles are packed before Pull. Godot used to drop such frames
# (a fixed 4096-word buffer) and the smoke rose straight up; now the buffer starts at the first frame's size
# and grows. Same frames as Unreal's
# Libera.Runtime.Spawnable.Fluid3DLargeWorldField (one start frame, then 66 of 1/30 s), whose totals are below.
# Stage fluid-world-large.lfxp (CommentImageSmokeTests --world-field-fixtures <dir>) and FluidWind.lfxp
# (--particle-sample-fixtures <dir>) next to this script.

# Unreal 5.9 D3D12 after 2.2 s: total density, density-weighted velocity x and density-weighted cell x.
const UNREAL := {"density": 80.908, "drift": 34.7802, "centre": 20.9307}


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	var player: Variant = load_player(viewport)
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://fluid-world-large.lfxp")) == 0,
			"fluid-world-large loads: " + player.get_gpu_error()):
		return
	# Stepped by hand like Unreal's ticks (#188).
	player.set_process_internal(false)
	if not check(player._advance(0.0) == 0, "Starts: " + player.get_gpu_error()):
		return
	for frame in range(66):
		if not check(player._advance(1.0 / 30.0) == 0, "Advances: " + player.get_gpu_error()):
			return
		await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
	var fields: Dictionary = player._test_read_fluid_3d()
	if not check(int(fields.get("result", -1)) == 0, "Published readback: " + str(fields.get("error", ""))):
		return
	var words := int(fields.world_field_words)
	var capacity := int(fields.world_field_capacity)
	var w := int(fields.width)
	var cells := w * int(fields.height) * int(fields.depth)
	var data: PackedFloat32Array = fields.published
	var density := 0.0
	var drift := 0.0
	var centre := 0.0
	for index in range(cells):
		var m := index * 4
		density += data[m + 3]
		drift += data[m + 3] * data[m]
		centre += data[m + 3] * (index % w + 0.5)
	centre /= maxf(density, 1e-9)
	print("Fluid3DLargeWorldField %dx%dx%d: density %.3f, drift %.4f, centre x %.4f; World Fields %d words in a %d-word buffer" % [
		w, fields.height, fields.depth, density, drift, centre, words, capacity])
	if not check(words > 4096, "The World Field frame is over 4096 words (%d)" % words):
		return
	# The crowd never changes, so the buffer is exactly the first frame's size: it starts at the needed size.
	if not check(capacity == words, "The World Field buffer is the frame's size (%d words for %d)" % [capacity, words]):
		return
	if not check(drift > 1e-2 and centre > w * 0.5, "Pull draws the smoke towards +x (drift %.4f, centre %.4f)" % [drift, centre]):
		return
	# Parity with Unreal (same plan and shader source; GPUs differ in float rounding).
	if not check(absf(density - UNREAL.density) <= 0.02 * maxf(UNREAL.density, 1.0), "Density %.3f matches Unreal %.3f" % [density, UNREAL.density]):
		return
	if not check(absf(drift - UNREAL.drift) <= 0.05 * maxf(absf(UNREAL.drift), 1e-3), "Drift %.4f matches Unreal %.4f" % [drift, UNREAL.drift]):
		return
	if not check(absf(centre - UNREAL.centre) <= 0.05, "Centre x %.4f matches Unreal %.4f" % [centre, UNREAL.centre]):
		return
	player.stop()
	# A Fluid 2D has the same buffer (it used to be a fixed 4 MiB).
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://FluidWind.lfxp")) == 0, "FluidWind loads: " + player.get_gpu_error()):
		return
	for frame in range(5):
		if not check(player._advance(1.0 / 60.0) == 0, "FluidWind advances: " + player.get_gpu_error()):
			return
		await process_frame
	fields = player._test_read_fluid_fields()
	words = int(fields.get("world_field_words", -1))
	capacity = int(fields.get("world_field_capacity", -1))
	if not check(words > 0 and capacity == words, "A Fluid 2D's World Field buffer is the frame's size (%d words for %d)" % [capacity, words]):
		return
	player.stop()
	print("PASS Fluid 3D World Field frame over 4096 words (Godot)")
	quit(0)
