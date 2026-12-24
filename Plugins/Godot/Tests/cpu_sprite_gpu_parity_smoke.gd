extends SceneTree

# #151 fix 2b (docs/design/cpu-particle-speed.md): a CPU Sprite Renderer with a GPU program draws through the GPU
# sprite chain. For each fixture the test hook draws the same live particles once on the CPU path and once on the GPU
# path and compares every quad instance (axes, position, normal direction, color) and channels 4-19 within float
# tolerance. Fixtures: the comparison fountain (Procedural Material), a CPU sprite composition (atlas flipbook, parts),
# the fountain whose Render Graph reads Time (#368), a Direct Draw sprite and the CameraDustAhead sample (its program reads Normalized Age from CustomData, attribute 12).
# #285 stage 2: a CPU Model Renderer (the Direct Draw model, a bound cube) takes the same chain with the model-instances
# kernel (the MultiMesh route); its Transform3D and colour equal the CPU path's, and the statistics name the route.
# #310: the reach the GPU reduces to one number for the Auto bounds equals Core's over the same instances, also when the
# mirror pass moved members to the mirrored MultiMesh (the mirrored Render Graph model).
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
	for entry in [["engine-fountain-sim-1k", 91], ["engine-fountain-time-1k", 31], ["cpu-composition", 18], ["direct-sprite", 91], ["CameraDustAhead", 91]]:
		await exercise(entry[0], entry[1])
	await exercise("direct-model", 31, true)
	var mirrored: Dictionary = await exercise("model-mirrored-render", 5, true)
	check(int(mirrored.get("gpu_mirrored", 0)) > 0, "model-mirrored-render: the mirror pass moved a member (%s)" % mirrored)
	if failures == 0:
		print("PASS: CPU sprites and models on the GPU chain match the CPU path")
	quit(0 if failures == 0 else 1)


func exercise(name: String, frames: int, model := false) -> Dictionary:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	if not check(not bytes.is_empty(), "%s: fixture is missing" % name):
		return {}
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	# The composition's default material plays its atlas (sprite_smoke binds it the same way).
	var atlas := Image.load_from_file(ProjectSettings.globalize_path("res://atlas.png"))
	if atlas != null and not atlas.is_empty():
		player.set_texture_binding(ATLAS, ImageTexture.create_from_image(atlas))
	if model:
		player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new())
		player.set_mesh_binding("/Game/Tests/Transparent", BoxMesh.new())
	if not check(player._play_package(bytes) == 0, "%s: plays" % name):
		player.queue_free()
		return {}
	player.set_process_internal(false)
	# Fill the effect for a while, one 1/60 s step per frame.
	for step in range(frames):
		if player._advance(1.0 / 60.0) != 0:
			check(false, "%s: advances" % name)
			player.queue_free()
			return {}
		await process_frame
	var parity: Dictionary = player._test_cpu_model_parity() if model else player._test_cpu_sprite_parity()
	print("OBS %s: %s" % [name, parity])
	if model:
		var stats: Dictionary = player.get_render_stats()
		print("OBS %s: route MultiMesh, GPU-built CPU models %d" % [name, stats.get("cpu_model_gpu_draws", 0)])
		check(int(stats.get("cpu_model_gpu_draws", 0)) > 0, "%s: the statistics show the GPU route" % name)
	if check(int(parity.get("result", -1)) == 0 and bool(parity.get("eligible", false)),
			"%s: a CPU %s draws through the GPU chain (%s)" % [name, "model" if model else "sprite", parity]):
		check(int(parity.get("instances", 0)) > 0, "%s: instances to compare" % name)
		check(int(parity.get("failures", -1)) == 0,
				"%s: GPU instances match the CPU path (%s)" % [name, parity.get("first_failure", "")])
		var reach := float(parity.get("reach", -1.0))
		var reference := float(parity.get("reach_reference", -1.0))
		check(bool(parity.get("reach_measured", false)) and reference >= 0.0 and
				absf(reach - reference) <= 1e-4 * maxf(1.0, reference),
				"%s: the GPU's reach %f is Core's %f" % [name, reach, reference])
	player.stop()
	player.queue_free()
	await process_frame
	return parity
