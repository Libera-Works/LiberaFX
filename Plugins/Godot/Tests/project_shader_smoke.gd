extends SceneTree

# #326, a trial (docs/design/shared-contracts.md 8.7): an operator that is a shader function of the project runs in Godot.
# - Without the project's interpreter a package with the operator is refused and names the node pack.
# - With it the function gives the values of the built-in Smoothstep, which computes the same curve, and an effect without the
#   operator gives the same particles on the larger interpreter as on the shipped one, bit for bit.
# - A function that does not compile is reported with its file and line, stops only the effects that use it, and the others play.
# Fixtures: LiberaFx.Tests --project-shader-fixtures, then LiberaFxConverter shaders --project (regen-fixtures.py).
# Requires LIBERAFX_GODOT_TEST_HOOKS and a RenderingDevice.

const GpuParticles := preload("res://gpu_particles.generated.gd")
const SETTING := "libera_fx/shaders/project_interpreter"
const STEP := 1.0 / 60.0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		quit(1)
	return condition


func start(file: String) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	player.set_process(false)
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	bytes[28] = 0 # a root with GPU particles only is ended by hand, as in the other package smokes
	player.set_meta("result", player.play_package(bytes))
	return player


# The particles after 40 steps, or an empty array.
func particles(file: String) -> PackedByteArray:
	var player: Variant = start(file)
	if not check(player.get_meta("result") == 0, "%s plays: %s" % [file, player.get_gpu_error()]):
		return PackedByteArray()
	for frame in 40:
		if not check(player.advance(STEP) == 0, "%s advances: %s" % [file, player.get_gpu_error()]):
			return PackedByteArray()
		await process_frame
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "readback: " + str(read.get("error", ""))):
		return PackedByteArray()
	var state: PackedFloat32Array = read["state"]
	player.queue_free()
	return state.to_byte_array()


func refused(file: String, parts: Array) -> bool:
	var player: Variant = start(file)
	var told: String = player.get_gpu_error()
	if not check(player.get_meta("result") != 0, file + " must be refused"):
		return false
	for part in parts:
		if not check(told.contains(part), "%s: '%s' is not in: %s" % [file, part, told]):
			return false
	print("refused: ", told)
	player.queue_free()
	return true


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	if not refused("project-own.lfxp", ["studio.nodes.fx", "not in this engine's shaders"]):
		return
	var shipped: PackedByteArray = await particles("project-plain.lfxp")

	ProjectSettings.set_setting(SETTING, "res://project-good.json")
	var own: PackedByteArray = await particles("project-own.lfxp")
	var plain: PackedByteArray = await particles("project-plain.lfxp")
	if shipped.is_empty() or own.is_empty() or plain.is_empty():
		return
	if not check(plain == shipped, "An effect without the operator is the same on both interpreters"):
		return
	var alive := 0
	var changing := 0
	var worst := 0.0
	for index in shipped.size() / GpuParticles.STRIDE:
		if not GpuParticles.alive(shipped, index):
			continue
		alive += 1
		var expected := GpuParticles.color(shipped, index)
		var given := GpuParticles.color(own, index)
		worst = maxf(worst, (expected - given).abs()[(expected - given).abs().max_axis_index()])
		if expected.x > 0.01 and expected.x < 0.99:
			changing += 1
	print("PROJECT_SHADER particles=%d inside_the_curve=%d worst_difference=%g" % [alive, changing, worst])
	if not check(alive > 0 and changing > 0 and worst < 1e-5, "The project's function gives the built-in values"):
		return

	if not refused("project-broken.lfxp", ["studio.nodes.fx", "does not match"]):
		return
	ProjectSettings.set_setting(SETTING, "res://project-broken.json")
	if not refused("project-broken.lfxp", ["studio.nodes.fx/shaders/step.lsl, line 4", "missing"]):
		return
	var after: PackedByteArray = await particles("project-plain.lfxp")
	if not check(after == shipped, "Other effects still play on the shipped interpreter"):
		return
	if not refused("project-broken.lfxp", ["studio.nodes.fx", "not in this engine's shaders"]):
		return
	print("LIBERA_PROJECT_SHADER_SMOKE_OK")
	quit(0)
