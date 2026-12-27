extends SceneTree

# #404 set_instance_property and get_instance_property of one instance, same expectations as Unity's
# RunInstanceGameIoEditorBatch and Unreal's Libera.Runtime.Spawnable.InstanceGameIoFacade: two instances of a Spawnable Group
# each keep their own "speed" (a number) and "matrix" (16 numbers), and their graphs hand them back as "result" and "matrixResult".
# What does not exist, or does not fit, is refused and changes nothing.
# Fixture: InstanceGameIo.lfxp and .container of LiberaFx.Tests --game-io.

const OK := 0
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var bytes := FileAccess.get_file_as_bytes("res://InstanceGameIo.lfxp")
	if bytes.is_empty() or player._play_package(bytes) != OK or not player.is_playing():
		push_error("FAIL: InstanceGameIo.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)
	var container := uuid(FileAccess.get_file_as_bytes("res://InstanceGameIo.container"))
	check(player._advance(1.0 / 60.0) == OK, "first advance")
	check(player.send_signal("spawn") == OK and player.send_signal("spawn") == OK, "two instances are asked for")
	check(player._advance(1.0 / 60.0) == OK, "advance after the spawns")
	var instances: Array[int] = []
	for instance_id in range(1, 65):
		if player.get_instance_target(container, instance_id) != 0:
			instances.append(instance_id)
	if not check(instances.size() == 2, "two instances live: %s" % [instances]):
		quit(1)
		return

	var speeds: Array[PackedFloat64Array] = [PackedFloat64Array([17.25]), PackedFloat64Array([29.5])]
	var matrices: Array[PackedFloat64Array] = [PackedFloat64Array(), PackedFloat64Array()]
	for lane in 16:
		matrices[0].append(1.5 + lane)
		matrices[1].append(101.25 + lane)
	for index in 2:
		check(player.get_instance_property(container, instances[index], "speed") == PackedFloat64Array([0.0]), "speed begins at 0")
	for index in 2:
		check(player.set_instance_property(container, instances[index], "speed", speeds[index]) == OK, "speed of instance %d" % index)
		check(player.set_instance_property(container, instances[index], "matrix", matrices[index]) == OK, "matrix of instance %d" % index)
	check(player._advance(1.0 / 60.0) == OK, "advance after the values")
	each_has_its_own(player, container, instances, speeds, matrices)

	# #593: the same by number.
	var speed: int = player.name_id("speed")
	check(player.set_instance_property_id(container, instances[0], speed, PackedFloat64Array([3.5])) == OK
		and player.get_instance_property_id(container, instances[0], speed) == player.get_instance_property(container, instances[0], "speed"), "by number")
	check(player.set_instance_property_id(container, instances[0], speed, speeds[0]) == OK, "and back")
	check(player.set_instance_property_id(container, instances[0], 0, speeds[0]) == player.set_instance_property(container, instances[0], "", speeds[0]), "no name")
	check(player.fire_instance_signal_id(container, instances[0], player.name_id("nothing")) == player.fire_instance_signal(container, instances[0], "nothing"), "no such Signal")

	var gone: int = instances.max() + 100
	check(player.set_instance_property(container, gone, "speed", speeds[0]) != OK, "no such instance")
	check(player.set_instance_property(container, instances[0], "nothing", speeds[0]) != OK, "no such property")
	check(player.set_instance_property(container, instances[0], "speed", PackedFloat64Array([1.0, 2.0])) != OK, "two numbers for one")
	check(player.set_instance_property(container, instances[0], "speed", PackedFloat64Array()) != OK, "no number")
	check(player.set_instance_property("not a uuid", instances[0], "speed", PackedFloat64Array([1.0])) != OK, "no such group")
	check(player.get_instance_property(container, gone, "speed").is_empty()
		and player.get_instance_property(container, instances[0], "nothing").is_empty(), "what is not there reads as nothing")
	check(player._advance(1.0 / 60.0) == OK, "advance after the refused values")
	each_has_its_own(player, container, instances, speeds, matrices)
	player.queue_free()
	if failures == 0:
		print("PASS: Godot sets and reads the properties of one instance")
	quit(0 if failures == 0 else 1)


func each_has_its_own(player: Variant, container: String, instances: Array[int], speeds: Array[PackedFloat64Array],
		matrices: Array[PackedFloat64Array]) -> void:
	for index in 2:
		for port in ["speed", "result", "matrix", "matrixResult"]:
			var wanted: PackedFloat64Array = speeds[index] if port in ["speed", "result"] else matrices[index]
			var seen: PackedFloat64Array = player.get_instance_property(container, instances[index], port)
			check(seen == wanted, "%s of instance %d: %s, not %s" % [port, index, seen, wanted])


func uuid(bytes: PackedByteArray) -> String:
	var hex := bytes.hex_encode()
	return "%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)]


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
