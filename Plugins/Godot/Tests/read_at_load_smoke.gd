extends SceneTree

# #589: a game reads the package of an effect when Godot loads its resource, on another thread, and the first play reads nothing.
const WAIT_MSEC := 5000
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


func readings() -> int:
	return ClassDB.class_call_static("LiberaFxEffect", "_test_package_readings")


# As Godot sets what the import saved.
func loaded(bytes: PackedByteArray) -> Resource:
	var package: Resource = load("res://liberafx_package.gd").new()
	package.package_bytes = bytes
	package.import_checked = true
	return package


func wait_for(count: int) -> bool:
	var until := Time.get_ticks_msec() + WAIT_MSEC
	while readings() != count and Time.get_ticks_msec() < until:
		await process_frame
	return readings() == count


func play(package: Resource) -> void:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package
	root.add_child(effect)
	check(effect.play() == 0, "It does not play: " + str(effect.get_gpu_error()))
	for frame in 3:
		await process_frame
	check(effect.get_gpu_error() == "", str(effect.get_gpu_error()))
	effect.queue_free()
	await process_frame


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION) and GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
		push_error("FAIL: extension library not loaded")
		quit(1)
		return
	var bytes := FileAccess.get_file_as_bytes("res://direct-sprite.lfxp")
	check(not bytes.is_empty(), "direct-sprite.lfxp is missing")
	var before := readings()
	var package := loaded(bytes)
	check(await wait_for(before + 1), "the package was not read when its resource was loaded")
	await play(package)
	await play(package)
	check(readings() == before + 1, "a play read the package again, %d times" % (readings() - before - 1))

	# The resource gets other bytes, and then goes: what was read for it goes too.
	package.package_bytes = PackedByteArray()
	check(package.plan == null, "other bytes, and the plan is still held")
	await process_frame # the last play of it is let go in the frame after its node
	package = loaded(bytes)
	check(await wait_for(before + 2), "the package of a resource that went was still held")
	package = null

	# A thread that loads resources reads by itself. It is not the one that the game waits for.
	var thread := Thread.new()
	thread.start(loaded.bind(bytes))
	package = thread.wait_to_finish()
	check(readings() == before + 3, "a loading thread did not read the package")
	await play(package)
	check(readings() == before + 3, "a play read again what a loading thread had read")
	print("Read at load smoke passed." if failures == 0 else "Read at load smoke failed.")
	quit(1 if failures else 0)
