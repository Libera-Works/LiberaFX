extends SceneTree

# An effect that comes, goes and comes again: the models and pictures that its plays share are still there when none of them is left, and go
# with the effect's package resource. Godot cannot list its meshes, so the bytes of the card's buffers and textures tell.
const NAMES := ["FixedModel", "EnergyBall", "Petals", "FresnelBall", "vertex-animation"]
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


# What the card holds once the frames that still use it are over.
func held() -> int:
	for frame in 8:
		await process_frame
	return int(Performance.get_monitor(Performance.RENDER_BUFFER_MEM_USED) + Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED))


# Starts the effect, draws some frames and takes it away.
func play(package: Resource, name: String) -> void:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.package = package
	root.add_child(effect)
	check(effect.play() == 0, name + " does not play: " + str(effect.get_gpu_error()))
	for frame in 4:
		await process_frame
	effect.queue_free()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION) and GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
		push_error("FAIL: extension library not loaded")
		quit(1)
		return
	var camera := Camera3D.new()
	camera.position = Vector3(0, 0, 5)
	root.add_child(camera)
	var script: GDScript = load("res://liberafx_package.gd")
	for name in NAMES:
		var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		check(not bytes.is_empty(), name + ".lfxp is missing")
		# What the first effect of its kind sets up for the whole game (shaders, pools) is not of this asset.
		for warm in 2:
			var other: Resource = script.new()
			other.package_bytes = bytes
			await play(other, name)
			other = null
			await held()
		var base := await held()
		var package: Resource = script.new()
		package.package_bytes = bytes
		await play(package, name)
		var idle := await held()
		await play(package, name)
		var again := await held()
		print("ASSET KEEPS %s: %d bytes stay" % [name, idle - base])
		check(idle > base, name + ": what the plays share went with the last one")
		check(again == idle, "%s: the next play left %d bytes more" % [name, again - idle])
		package = null
		var gone := await held()
		check(gone == base, "%s: %d bytes stay without the package" % [name, gone - base])
	if failures == 0:
		print("PASS: what the plays of an effect share stays while its package is loaded")
	quit(0 if failures == 0 else 1)
