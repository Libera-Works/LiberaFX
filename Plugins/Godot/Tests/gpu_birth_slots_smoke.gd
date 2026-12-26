extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #574: where the GPU puts births, read back from ordinary playback. They take the slots after the last birth, and at the end
# of the buffer the same step goes on at slot 0. A slot whose particle still lives keeps it, and that birth is left out.
# - gpu-children-small: 256 slots, 128 births a second, each lives for a whole turn of the buffer, so births meet living particles.
#   Pause then keeps every byte of the buffer, and Resume goes on from there.
# - gpu-children-sorted: 4096 slots, 300 births a second, so every slot is free and a step gives births on both sides of the end.
# Requires LIBERAFX_GODOT_TEST_HOOKS.
const STEPS := 70


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 9)
	camera.make_current()
	var player: Variant = start("res://gpu-children-small.lfxp", 0.07)
	if player == null or not await births(player, 256, 128.0, 0.07, false) or not await pause(player):
		return
	player.free()
	player = start("res://gpu-children-sorted.lfxp", 0.21)
	if player != null and await births(player, 4096, 300.0, 0.21, true):
		print("GPU birth slots: in order over the end of the buffer; Pause keeps them")
		quit(0)


func start(package: String, delta: float) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not check(player._play_package(FileAccess.get_file_as_bytes(package)) == 0, "Play %s: %s" % [package, player.get_gpu_error()]):
		return null
	player.set_process_internal(false)
	if not check(player._advance(delta) == 0 and player.send_signal("Child", Vector3.ZERO) == 0, "The child starts"):
		return null
	return player


func births(player: Variant, slots: int, rate: float, delta: float, all_free: bool) -> bool:
	var before := PackedByteArray()
	var total := 0
	var crossed := 0
	var left_out := 0
	for step in STEPS:
		if not check(player._advance(delta) == 0, "Step %d: %s" % [step, player.get_gpu_error()]):
			return false
		var now := read(player)
		if now.is_empty():
			return false
		var count := GpuParticles.count(now)
		if not check(count == slots, "%d slots, not %d" % [slots, count]):
			return false
		var born := {}
		for slot in count:
			if not GpuParticles.alive(now, slot):
				continue
			var was_alive := not before.is_empty() and GpuParticles.alive(before, slot)
			if not was_alive or GpuParticles.seed(now, slot) != GpuParticles.seed(before, slot):
				born[slot] = true
			elif not check(GpuParticles.age(now, slot) > GpuParticles.age(before, slot), "Step %d: slot %d keeps its particle, which gets older" % [step, slot]):
				return false
		var until := floori(rate * delta * (step + 1) + 0.001)
		var expected := {}
		for birth in range(total, until):
			if before.is_empty() or not GpuParticles.alive(before, birth % count):
				expected[birth % count] = true
			else:
				left_out += 1
		if not check(born.has_all(expected.keys()) and born.size() == expected.size(), "Step %d: births %d to %d belong in the slots %s, but they are in %s" % [step, total, until, expected.keys(), born.keys()]):
			return false
		if expected.has(count - 1) and expected.has(0):
			crossed += 1
		total = until
		before = now
		await process_frame
	if all_free:
		return check(crossed == 1 and left_out == 0, "Births of one step cross the end of the buffer (%d times), none is left out (%d)" % [crossed, left_out])
	return check(total > 2 * slots and left_out > 0, "Two turns of the buffer (%d births) meet living particles (%d)" % [total, left_out])


func pause(player: Variant) -> bool:
	player.set_paused(true)
	await process_frame
	var before := read(player)
	for frame in 5:
		await process_frame
	if not check(not before.is_empty() and read(player) == before, "Pause must keep every byte of the particles"):
		return false
	player.set_paused(false)
	var frames := 0
	while frames < 60 and read(player) == before:
		frames += 1
		await process_frame
	var after := read(player)
	var kept := 0
	for slot in GpuParticles.count(before):
		if GpuParticles.alive(before, slot) and GpuParticles.alive(after, slot) and GpuParticles.seed(before, slot) == GpuParticles.seed(after, slot):
			if not check(GpuParticles.age(after, slot) > GpuParticles.age(before, slot), "Resume: the particle in slot %d goes on" % slot):
				return false
			kept += 1
	return check(kept > 100, "Resume goes on with the particles from before (%d)" % kept)


func read(player: Variant) -> PackedByteArray:
	var fields: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(fields.get("result", -1) == 0, "GPU particle readback: " + str(fields.get("error", ""))):
		return PackedByteArray()
	return (fields.state as PackedFloat32Array).to_byte_array()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("GPU_BIRTH_SLOTS_FAIL: " + message)
		quit(1)
	return condition
