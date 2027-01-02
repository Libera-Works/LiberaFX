extends SceneTree

# What is read of the draws of an effect (#135): once for its package resource, again when what it was read from is another, and gone with the
# resource. _test_prepared_draws counts the readings that a package holds.
const NAMES := ["direct-sprite", "gpu-children-small"]
const SLOTS := '{"version":1,"renderTargetSlots":[{"name":"Glow","channels":[{},{},{},{}],"blend":"Add","clear":[0,0,0,0]}],"sharedPointNames":[]}'
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


# Plays the effect for some frames beside `others` of the same package. Returns how often its draws were read, and how many are held then.
func play(package: Resource, name: String, prepare := Callable(), others := 0) -> Dictionary:
	var effects: Array = []
	for index in 1 + others:
		var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
		effect.autoplay = false
		effect.package = package
		root.add_child(effect)
		effects.append(effect)
	if prepare.is_valid():
		prepare.call(effects[0])
	var before: Dictionary = effects[0]._test_prepared_draws()
	for effect in effects:
		check(effect.play() == 0, name + " does not play: " + str(effect.get_gpu_error()))
	for frame in 4:
		await process_frame
	var after: Dictionary = effects[0]._test_prepared_draws()
	for effect in effects:
		check(effect.get_gpu_error() == "", name + ": " + str(effect.get_gpu_error()))
		effect.queue_free()
	await process_frame
	return {"read": after.read - before.read, "alive": after.alive}


func alive() -> int:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	var held: int = effect._test_prepared_draws().alive
	effect.free()
	return held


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
		var package: Resource = script.new()
		package.package_bytes = bytes
		check((await play(package, name)).read == 1, name + ": the first play reads its draws")
		check((await play(package, name, Callable(), 3)).read == 0, name + ": the plays after it read them again")

		# The game's own asset: that play reads for itself, and leaves what is held alone.
		var own := await play(package, name, func(effect: Variant) -> void: effect.set_mesh_binding("own", BoxMesh.new()))
		check(own.read == 0 and own.alive == 1, name + ": a play with an asset of its own changed what the package holds")
		check((await play(package, name)).read == 0, name + ": the play after one with an asset of its own read again")

		# An asset of the package is another, and then the shader of the same material.
		var material := ShaderMaterial.new()
		material.shader = Shader.new()
		package.resource_overrides = {"some-material": material}
		check((await play(package, name)).read == 1, name + ": another asset of the package was not noticed")
		check((await play(package, name)).read == 0, name + ": the same assets were read again")
		material.shader = Shader.new()
		check((await play(package, name)).read == 1, name + ": another shader of a material was not noticed")

		# The render target slots of the project.
		var slots: PackedByteArray = ClassDB.class_call_static("LiberaRenderTargets", "convert_slot_definitions", SLOTS)
		check(ClassDB.class_call_static("LiberaRenderTargets", "set_slot_definitions", slots), name + ": the project takes other render target slots")
		check((await play(package, name)).read == 1, name + ": other render target slots were not noticed")
		ClassDB.class_call_static("LiberaRenderTargets", "reset_slot_definitions")

		package = null
		await process_frame
		check(alive() == 0, "%s: %d readings stay without the package" % [name, alive()])
	if failures == 0:
		print("PASS: the draws of an effect are read once")
	quit(0 if failures == 0 else 1)
