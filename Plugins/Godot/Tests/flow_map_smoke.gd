extends SceneTree

# #455 (docs/design/fluid-fields.md): a Flow Map is a fluid that stands still, made once for each of its readers. In "flow-map-many" one
# Spawnable Group is started 20 times at once and each instance has its own Flow Map: they are not among the 16 fluids that an effect may
# step, and they share the texture that was uploaded once. In "flow-map-again" the only reader is a group that ends after 1.5 s and starts
# again after 3 s: it reads the second time too. A read-back that the graphics card loses is made again.
# Same expectations as Unreal's Libera.Runtime.FlowMap and Unity's LiberaFlowMapVerification.
# Fixtures: CommentImageSmokeTests --world-field-fixtures <dir>. Requires LIBERAFX_GODOT_TEST_HOOKS.

const FLOW_MAP := "/Game/FX/T_FlowMapFixture.T_FlowMapFixture"
const GROUPS := 20

var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded")
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 10)
	camera.make_current()

	var many := await play("flow-map-many", 60)
	check(many.size() == GROUPS, "Every group has its Flow Map: %d" % many.size())
	check(many.all(func(field): return field.deliveries == 1 and field.max_speed > 0.8), "Each is read back once: " + str(many))
	var maps := {}
	for field in many:
		maps[field.map] = true
	check(maps.size() == 1, "One texture is uploaded once: %d" % maps.size())

	var again := await play("flow-map-again", 45)
	check(again.size() == 1 and again[0].deliveries == 1, "The first group reads the map: " + str(again))
	again = await play("flow-map-again", 210)
	check(again.size() == 1 and again[0].deliveries == 2, "The second group reads it too, after a time without a reader: " + str(again))

	var lost := await play("flow-map-many", 60, GROUPS)
	check(lost.size() == GROUPS and lost.all(func(field): return field.deliveries == 1), "A lost read-back is made again: " + str(lost))
	if failures == 0:
		print("PASS: Godot Flow Maps in many groups, for a reader that comes back, and after a lost read-back")
	quit(1 if failures > 0 else 0)


func play(name: String, frames: int, lose := 0) -> Array:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBAF)
	for index in 4:
		image.set_pixel(index % 2, index / 2, Color(0.25 if index % 2 else 0.75, 0.875 if index > 1 else 0.125, 0, 1))
	player.set_texture_binding(FLOW_MAP, ImageTexture.create_from_image(image))
	player._test_lose_fluid_readbacks(lose)
	check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % name)) == 0, "%s plays: %s" % [name, player.get_gpu_error()])
	player.set_process_internal(false)
	for frame in frames:
		var result: int = player._advance(1.0 / 60.0)
		if result != 0:
			check(false, "%s, frame %d: %d, %s" % [name, frame, result, player.get_gpu_error()])
			break
		await process_frame
	var fields: Array = player._test_fluid_fields()
	player.stop()
	player.queue_free()
	await process_frame
	return fields


func check(condition: bool, message: String) -> void:
	if condition: return
	push_error("FAIL: " + message)
	failures += 1
