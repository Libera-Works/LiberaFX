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
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	if not check(player.set_texture_binding(TEXTURE, ImageTexture.create_from_image(image)) == 0, "Texture binds"):
		return
	if not check(player.play_package(package) == 0, "Direct Draw ribbon package loads"):
		return
	player.set_process(false)
	for seconds in [0.0, 0.5, 10.0]:
		if not check(player.advance(seconds) == 0, "Direct Draw ribbon advances"):
			return
		var stats: Dictionary = player.get_render_stats()
		var bounds: AABB = stats.get("ribbon_bounds", AABB())
		var center := bounds.get_center()
		if not check(stats.get("ribbon_vertices", 0) == 4 and absf(center.x - 1.5) < 1e-3 and
				absf(center.y - 2.0) < 0.1 and absf(center.z - 3.0) < 0.1 and absf(bounds.size.x - 1.0) < 1e-3,
				"The ribbon spans x 1..2 around (1.5, 2, 3) after %.1f s: %s" % [seconds, stats]):
			return
	player.stop()
	player.free()
	print("PASS: Godot draws a Direct Draw ribbon placed by its Render Graph and Draw Matrix")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
