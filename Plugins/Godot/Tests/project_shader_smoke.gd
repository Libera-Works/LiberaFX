extends SceneTree

# #326, a trial (docs/design/shared-contracts.md 8.7): an operator that is a shader function of the project runs in Godot.
# - Without the project's interpreter a package with the operator is refused and names the node pack.
# - A package that was exported with another table of the built-in instructions is refused and names their pack.
# - With it the function gives the values of the built-in Smoothstep, which computes the same curve, and an effect without the
#   operator gives the same particles on the larger interpreter as on the shipped one, bit for bit.
# - A later version of the pack (8.8): with another function the package plays with the new values, one log line and the statistics say
#   so; without the operator, or with another input, it is refused and the message names the operator and both versions.
# - A function that does not compile is reported with its file and line, stops only the effects that use it, and the others play.
# Fixtures: LiberaFx.Tests --project-shader-fixtures, then LiberaFxConverter shaders --project (regen-fixtures.py).
# Requires LIBERAFX_GODOT_TEST_HOOKS and a RenderingDevice.

const GpuParticles := preload("res://gpu_particles.generated.gd")
const Blocks := preload("res://package_blocks.generated.gd")
const SETTING := "libera_fx/shaders/project_interpreter"
const STEP := 1.0 / 60.0

var log_lines := LogLines.new()
var node_packs: Array = [] # of the statistics of the last effect that played


class LogLines:
	extends Logger
	var lock := Mutex.new()
	var lines: Array[String] = []

	func _log_message(message: String, _error: bool) -> void:
		lock.lock()
		lines.append(message)
		lock.unlock()

	func with(text: String) -> Array:
		lock.lock()
		var found := lines.filter(func(line: String) -> bool: return line.contains(text))
		lock.unlock()
		return found


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		print("FAIL: ", message) # push_error goes to another file
		push_error("FAIL: " + message)
		quit(1)
	return condition


func start(file: String, table := "") -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://" + file)
	bytes[28] = 0 # a root with GPU particles only is ended by hand, as in the other package smokes
	if table != "" and not check(Blocks.rename(bytes, Blocks.LFGE, "GpuOperatorPack", "table", table) > 0, file + " names its table of instructions"):
		return player
	player.set_meta("result", player._play_package(bytes))
	player.set_process_internal(false) # playing turns it on: the steps are made by hand
	return player


# The particles after 40 steps, or an empty array.
func particles(file: String) -> PackedByteArray:
	var player: Variant = start(file)
	if not check(player.get_meta("result") == 0, "%s plays: %s" % [file, player.get_gpu_error()]):
		return PackedByteArray()
	for frame in 40:
		if not check(player._advance(STEP) == 0, "%s advances: %s" % [file, player.get_gpu_error()]):
			return PackedByteArray()
		await process_frame
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "readback: " + str(read.get("error", ""))):
		return PackedByteArray()
	var state: PackedFloat32Array = read["state"]
	node_packs = player.get_statistics()["node_packs"]
	player.queue_free()
	return state.to_byte_array()


func refused(file: String, parts: Array, table := "") -> bool:
	var player: Variant = start(file, table)
	var told: String = player.get_gpu_error()
	if not check(player.get_meta("result") != 0, file + " must be refused"):
		return false
	for part in parts:
		if not check(told.contains(part), "%s: '%s' is not in: %s" % [file, part, told]):
			return false
	print("refused: ", told)
	player.queue_free()
	return true


# The good interpreter with another name in its list of packs, as a later version of the pack gives. The names of a block stand between zeros.
func use_edited(from: String, to: String) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://project-good.lfxshaders")
	if not check(rename(bytes, from, to) and rename(bytes, "1.0.0", "1.3.0"), "The interpreter has once " + from):
		return false
	var path := "user://project-%s.lfxshaders" % to.md5_text().left(8)
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_buffer(bytes)
	file.close()
	ProjectSettings.set_setting(SETTING, path)
	return true


func rename(bytes: PackedByteArray, from: String, to: String) -> bool:
	var name := from.to_utf8_buffer()
	var found := []
	var at := bytes.find(name[0])
	while at > 0 and at + name.size() < bytes.size():
		if bytes[at - 1] == 0 and bytes[at + name.size()] == 0 and bytes.slice(at, at + name.size()) == name:
			found.append(at)
		at = bytes.find(name[0], at + 1)
	if found.size() != 1 or to.length() != name.size():
		return false
	for index in name.size():
		bytes[found[0] + index] = to.unicode_at(index)
	return true


func largest(difference: Vector4) -> float:
	return difference.abs()[difference.abs().max_axis_index()]


func run() -> void:
	OS.add_logger(log_lines)
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	if not refused("project-own.lfxp", ["'studio.nodes.fx' 1.0.0 is not in this game's shaders", "LiberaFxConverter shaders --project"]):
		return
	if not refused("project-plain.lfxp", ["'libera.nodes.gpu' does not match this engine's shaders"], "00000000"):
		return
	var shipped: PackedByteArray = await particles("project-plain.lfxp")

	ProjectSettings.set_setting(SETTING, "res://project-good.lfxshaders")
	var own: PackedByteArray = await particles("project-own.lfxp")
	if not check(node_packs == [{"id": "studio.nodes.fx", "exported_version": "1.0.0", "version": "1.0.0", "changed": false}], "The statistics name the pack: " + str(node_packs)):
		return
	var plain: PackedByteArray = await particles("project-plain.lfxp")
	if not check(node_packs.is_empty(), "No pack in the statistics of an effect without the operator: " + str(node_packs)):
		return
	ProjectSettings.set_setting(SETTING, "res://project-changed.lfxshaders")
	var changed: PackedByteArray = await particles("project-own.lfxp")
	if not check(node_packs == [{"id": "studio.nodes.fx", "exported_version": "1.0.0", "version": "1.3.0", "changed": true}], "The statistics mark the changed pack: " + str(node_packs)):
		return
	await particles("project-own.lfxp")
	var told := log_lines.with("GPU node pack 'studio.nodes.fx': ") # not the refusals that this smoke prints
	if not check(told.size() == 1 and told[0].contains("this game's shaders have 1.3.0") and told[0].contains("exported with 1.0.0"), "One log line for the changed pack: " + str(told)):
		return
	if not check(not (shipped.is_empty() or own.is_empty() or plain.is_empty() or changed.is_empty()), "Every effect gives particles"):
		return
	if not check(plain == shipped, "An effect without the operator is the same on both interpreters"):
		return
	var alive := 0
	var changing := 0
	var worst := 0.0
	var worst_changed := 0.0
	for index in shipped.size() / GpuParticles.STRIDE:
		if not GpuParticles.alive(shipped, index):
			continue
		alive += 1
		var expected := GpuParticles.color(shipped, index)
		worst = maxf(worst, largest(expected - GpuParticles.color(own, index)))
		worst_changed = maxf(worst_changed, largest(Vector4.ONE - expected - GpuParticles.color(changed, index)))
		if expected.x > 0.01 and expected.x < 0.99:
			changing += 1
	print("PROJECT_SHADER particles=%d inside_the_curve=%d worst_difference=%s changed_pack=%s" % [alive, changing, worst, worst_changed])
	if not check(alive > 0 and changing > 0 and worst < 1e-5, "The project's function gives the built-in values"):
		return

	if not check(worst_changed < 1e-5, "The package plays with the changed function, which gives 1 - the curve"):
		return
	if not use_edited("Step", "Rise") or not refused("project-own.lfxp", ["(1.3.0) has no operator 'Step'", "exported with 1.0.0"]):
		return
	if not use_edited("value", "width") or not refused("project-own.lfxp",
			["The inputs of 'studio.nodes.fx/Step' changed", "exported with pack version 1.0.0", "shaders have 1.3.0"]):
		return
	ProjectSettings.set_setting(SETTING, "res://project-broken.lfxshaders")
	if not refused("project-broken.lfxp", ["studio.nodes.fx/shaders/step.lsl, line 4", "missing"]):
		return
	var after: PackedByteArray = await particles("project-plain.lfxp")
	if not check(after == shipped, "Other effects still play on the shipped interpreter"):
		return
	if not refused("project-broken.lfxp", ["studio.nodes.fx", "not in this game's shaders"]):
		return
	OS.remove_logger(log_lines)
	print("LIBERA_PROJECT_SHADER_SMOKE_OK")
	quit(0)
