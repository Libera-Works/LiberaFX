extends SceneTree

# #647: a Fluid 3D takes nothing away from the game. The Compositor of the WorldEnvironment goes on drawing while a fluid plays and after it, no camera
# gets one of its own instead, and a camera of another world that uses the same Compositor does not show the fluid.

const SIZE := 160


class Counter extends CompositorEffect:
	var calls := 0
	func _render_callback(_type: int, _data: RenderData) -> void:
		calls += 1


var failures := 0
var counter := Counter.new()
var compositor := Compositor.new()


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	counter.effect_callback_type = CompositorEffect.EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	compositor.compositor_effects = [counter]
	var here := place()
	var other := place()
	await frames(4)
	expect(await counted() > 0, "The effect of the game draws")
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	here.add_child(player)
	expect(player._play_package(FileAccess.get_file_as_bytes("res://Fluid3DSmoke.lfxp")) == 0, "The smoke plays")
	player.set_process_internal(false)
	for step in 40:
		player._advance(1.0 / 30)
		await process_frame
	await frames(3)
	expect(await counted() > 0, "It draws while a fluid plays")
	expect(here.get_camera_3d().compositor == null, "The camera got no Compositor that hides it")
	expect(lit(here) > 100, "The smoke is seen: %d pixels" % lit(here))
	expect(lit(other) == 0, "A camera in another world does not show it: %d pixels" % lit(other))
	player.free()
	await frames(4)
	expect(await counted() > 0 and lit(here) == 0, "It draws after the fluid, which is gone: %d pixels" % lit(here))
	if failures == 0:
		print("PASS: a Fluid 3D leaves the game its Compositor and stays in its world")
	quit(1 if failures else 0)


# A world with its WorldEnvironment and a camera that looks at the sample.
func place() -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var around := WorldEnvironment.new()
	around.environment = Environment.new()
	around.environment.background_mode = Environment.BG_COLOR
	around.environment.background_color = Color.BLACK
	around.compositor = compositor
	viewport.add_child(around)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0.6, 1.2, 3.0), Vector3(0.6, 0.8, -0.6))
	camera.make_current()
	return viewport


func counted() -> int:
	var before := counter.calls
	await frames(3)
	return counter.calls - before


func lit(viewport: SubViewport) -> int:
	var image := viewport.get_texture().get_image()
	var count := 0
	for y in SIZE:
		for x in SIZE:
			count += 1 if image.get_pixel(x, y).get_luminance() > 0.05 else 0
	return count


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func expect(condition: bool, label: String) -> void:
	if condition:
		return
	failures += 1
	push_error("FAIL: " + label)
