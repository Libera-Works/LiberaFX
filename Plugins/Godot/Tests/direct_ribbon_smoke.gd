extends SceneTree

# Direct Draw with a Ribbon card: a two-point Ribbon Point List, (0,0,0) to (1,0,0), placed by the
# ribbon's Render Graph with the Draw Matrix (translation (1, 2, 3)).
# Fixture: CommentImageSmokeTests --direct-draw-fixture res://direct-ribbon.lfxp ribbon.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	const TEXTURE = "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var package := FileAccess.get_file_as_bytes("res://direct-ribbon.lfxp")
	if not check(not package.is_empty(), "Direct Draw ribbon fixture is available"):
		return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	if not check(player.set_texture_binding(TEXTURE, ImageTexture.create_from_image(image)) == 0, "Texture binds"):
		return
	if not check(player._play_package(package) == 0, "Direct Draw ribbon package loads"):
		return
	player.set_process_internal(false)
	for seconds in [0.0, 0.5, 10.0]:
		if not check(player._advance(seconds) == 0, "Direct Draw ribbon advances"):
			return
		var stats: Dictionary = player.get_render_stats()
		var bounds: AABB = stats.get("ribbon_bounds", AABB())
		var center := bounds.get_center()
		if not check(stats.get("ribbon_vertices", 0) == 4 and absf(center.x - 1.5) < 1e-3 and
				absf(center.y - 2.0) < 0.1 and absf(center.z - 3.0) < 0.1 and absf(bounds.size.x - 1.0) < 1e-3,
				"The ribbon spans x 1..2 around (1.5, 2, 3) after %.1f s: %s" % [seconds, stats]):
			return
	if not await keeps_shadow_maps():
		return
	player.stop()
	player.free()
	print("PASS: Godot draws a Direct Draw ribbon placed by its Render Graph and Draw Matrix")
	quit(0)


# #476: Godot keeps the shadow map of a lamp until something that casts a shadow changes near it. A ribbon changes in each
# frame; it must not count, or the map with all that stands there is drawn again in each frame.
func keeps_shadow_maps() -> bool:
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(1.5, 3, 8), Vector3(1.5, 2, 3))
	camera.make_current()
	var lamp := OmniLight3D.new()
	lamp.position = Vector3(1.5, 4, 3)
	lamp.omni_range = 30
	lamp.shadow_enabled = true
	root.add_child(lamp)
	var box := MeshInstance3D.new()
	box.mesh = BoxMesh.new()
	box.position = Vector3(1.5, 0, 3)
	root.add_child(box)
	var ribbon := await shadow_draws(func() -> void: pass)
	var seen := RenderingServer.viewport_get_render_info(root.get_viewport_rid(),
		RenderingServer.VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RenderingServer.VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME)
	var moving_box := await shadow_draws(func() -> void: box.position.y += 0.01)
	for node: Node in [box, lamp, camera]:
		node.free()
	return check(seen >= 2, "The camera sees the box and the ribbon: %d draws" % seen) and \
		check(moving_box > 0, "A moving box draws the shadow map again: %d draws" % moving_box) and \
		check(ribbon == 0, "A ribbon that changes leaves the shadow map alone: %d draws" % ribbon)


func shadow_draws(each_frame: Callable) -> int:
	for frame in 20:
		each_frame.call()
		await process_frame
	return RenderingServer.viewport_get_render_info(root.get_viewport_rid(),
		RenderingServer.VIEWPORT_RENDER_INFO_TYPE_SHADOW, RenderingServer.VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
