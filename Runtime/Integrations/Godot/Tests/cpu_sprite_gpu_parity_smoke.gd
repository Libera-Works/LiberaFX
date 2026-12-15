extends SceneTree

# #151 fix 2b (docs/design/cpu-particle-speed.md): a CPU Sprite Renderer with a GPU program draws through the GPU
# sprite chain. For each fixture the test hook draws the same live particles once on the CPU path and once on the GPU
# path and compares every quad instance (axes, position, normal direction, color) and channels 4-19 within float
# tolerance. Fixtures: the comparison fountain (Procedural Material), a CPU sprite composition (atlas flipbook, parts),
# a Direct Draw sprite and the CameraDustAhead sample (its program reads Normalized Age from CustomData, attribute 12).
# Needs a RenderingDevice (a real window, Mobile or Forward+).
const ATLAS := "/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas"
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if not check(RenderingServer.get_rendering_device() != null, "a RenderingDevice renderer is required"):
		quit(1)
		return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(3, 2, 8), Vector3(0, 1, 0))
	camera.make_current()
	# Frames to fill each effect (1/60 s each): the composition's particles live well under a second.
	for entry in [["engine-fountain-sim-1k", 91], ["cpu-composition", 18], ["direct-sprite", 91], ["CameraDustAhead", 91]]:
		await exercise(entry[0], entry[1])
	if failures == 0:
		print("PASS: CPU sprites on the GPU sprite chain match the CPU path")
	quit(0 if failures == 0 else 1)


func exercise(name: String, frames: int) -> void:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	if not check(not bytes.is_empty(), "%s: fixture is missing" % name):
		return
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	# The composition's default material plays its atlas (sprite_smoke binds it the same way).
	var atlas := Image.load_from_file(ProjectSettings.globalize_path("res://atlas.png"))
	if atlas != null and not atlas.is_empty():
		player.set_texture_binding(ATLAS, ImageTexture.create_from_image(atlas))
	if not check(player.play_package(bytes) == 0, "%s: plays" % name):
		player.queue_free()
		return
	player.set_process(false)
	# Fill the effect for a while, one 1/60 s step per frame.
	for step in range(frames):
		if player.advance(step / 60.0) != 0:
			check(false, "%s: advances" % name)
			player.queue_free()
			return
		await process_frame
	var parity: Dictionary = player._test_cpu_sprite_parity()
	print("OBS %s: %s" % [name, parity])
	if check(int(parity.get("result", -1)) == 0 and bool(parity.get("eligible", false)),
			"%s: a CPU sprite draws through the GPU sprite chain (%s)" % [name, parity]):
		check(int(parity.get("instances", 0)) > 0, "%s: instances to compare" % name)
		check(int(parity.get("failures", -1)) == 0,
				"%s: GPU instances match the CPU path (%s)" % [name, parity.get("first_failure", "")])
	player.stop()
	player.queue_free()
	await process_frame
