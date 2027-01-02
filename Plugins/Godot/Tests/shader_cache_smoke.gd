extends SceneTree

# #268: every compute shader LIBERA FX compiles in Godot goes through one SPIR-V cache, so the second player of a
# package compiles nothing. Checks, with the test hook _test_shader_cache (compiles, hits since the process started):
# - a second player of the GPU procedural model package compiles no shader and reuses the first player's, and it draws
#   the same picture: both are advanced 60 times by 1/60 s by hand, and the two frames match pixel for pixel;
# - 1000 players of ElementHits (procedural textures, CPU sprites on the GPU) compile what the first two compiled and
#   nothing more (the second adds only the once-per-process batch shaders, #265).
# Prints the time to create the 1000 players and the first frame after (ms; provisional, measured on a shared machine).
# Needs a RenderingDevice: run windowed (not --headless).
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func lit_pixels(image: Image) -> int:
	var lit := 0
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			if image.get_pixel(x, y).get_luminance() > 0.2:
				lit += 1
	return lit


# 60 manual advances of 1/60 s (no wall-clock time), then the drawn frame.
func picture(player: Variant) -> Image:
	player.set_process_internal(false)
	for frame in 60:
		check(player._advance(1.0 / 60.0) == 0, "advance: " + player.get_gpu_error())
		await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "root")


func play(bytes: PackedByteArray, label: String) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	check(player._play_package(bytes) == 0, "%s plays: %s" % [label, player.get_gpu_error()])
	return player


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var model := FileAccess.get_file_as_bytes("res://gpu-procedural-model.lfxp")
	var hits := FileAccess.get_file_as_bytes("res://ElementHits.lfxp")
	if not check(not model.is_empty() and not hits.is_empty(), "fixtures are staged"):
		quit(1)
		return
	RenderingServer.set_default_clear_color(Color.BLACK)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()

	var first: Variant = play(model, "first GPU procedural model player")
	var first_image: Image = await picture(first)
	var first_lit := lit_pixels(first_image)
	var before: Dictionary = first.call("_test_shader_cache")
	first.queue_free()
	await process_frame
	var second: Variant = play(model, "second GPU procedural model player")
	var second_image: Image = await picture(second)
	var second_lit := lit_pixels(second_image)
	var after: Dictionary = second.call("_test_shader_cache")
	print("shader_cache_smoke: GPU procedural model: compiles %d -> %d, hits %d -> %d; lit pixels %d / %d" %
		[before.compiles, after.compiles, before.hits, after.hits, first_lit, second_lit])
	check(int(before.compiles) > 0, "the first player compiled its shaders through the cache")
	check(int(after.compiles) == int(before.compiles), "the second player compiles no shader (%d new)" %
		(int(after.compiles) - int(before.compiles)))
	# #304: the whole program (shader and pipeline) is reused, so the SPIR-V is not even asked for again.
	check(int(after.hits) + int(after.programs_reused) > int(before.hits) + int(before.programs_reused),
		"the second player reuses the first one's shaders")
	check(int(after.programs) == int(before.programs), "the second player makes no shader or pipeline")
	check(first_lit > 100, "the first player draws (%d lit pixels)" % first_lit)
	check(first_image.get_data() == second_image.get_data(), "the second player draws the same picture (%d vs %d lit pixels)" %
		[second_lit, first_lit])
	second.queue_free()
	await process_frame

	var launchers := []
	launchers.append(play(hits, "launcher 0"))
	# The first hit creates the shared CPU-sprite pipelines (once per process, not per player): count from after it.
	check(launchers[0].send_signal("HitFire", Vector3(1, 0, 0)) == 0, "launcher 0 takes a hit")
	for frame in 10:
		await process_frame
	var alone: Dictionary = launchers[0].call("_test_shader_cache")
	# #265: the first time two players' CPU sprites draw as one batch, the batch Render Graph and its values copy are
	# compiled (once per process, shared by every batch; one player alone never batches). A second launcher's hit
	# builds them, so the count below starts after every shader a batch of hits needs exists.
	launchers.append(play(hits, "launcher 1"))
	check(launchers[1].send_signal("HitFire", Vector3(-1, 0, 0)) == 0, "launcher 1 takes a hit")
	check(launchers[0].send_signal("HitFire", Vector3(1, 0, 0)) == 0, "launcher 0 takes a second hit")
	for frame in 10:
		await process_frame
	var one: Dictionary = launchers[0].call("_test_shader_cache")
	print("shader_cache_smoke: a second ElementHits player (first batch of hits): compiles %d -> %d, hits %d -> %d" %
		[alone.compiles, one.compiles, alone.hits, one.hits])
	var start := Time.get_ticks_usec()
	while launchers.size() < 1000:
		launchers.append(play(hits, "launcher %d" % launchers.size()))
	var create_ms := (Time.get_ticks_usec() - start) / 1000.0
	start = Time.get_ticks_usec()
	await process_frame
	var frame_ms := (Time.get_ticks_usec() - start) / 1000.0
	for frame in 10:
		await process_frame
	for launcher in launchers:
		launcher.send_signal("HitFire", Vector3(randf() * 4.0 - 2.0, randf(), 0.0))
	start = Time.get_ticks_usec()
	await process_frame
	var hit_ms := (Time.get_ticks_usec() - start) / 1000.0
	for frame in 10:
		await process_frame
	var all: Dictionary = launchers[0].call("_test_shader_cache")
	print("shader_cache_smoke: 1000 ElementHits players: created in %.1f ms, first frame %.1f ms, frame of 1000 hits %.1f ms; compiles %d -> %d, hits %d -> %d" %
		[create_ms, frame_ms, hit_ms, one.compiles, all.compiles, one.hits, all.hits])
	# #617: Direct3D 12 has room for a fixed number of descriptors. Of 1000 hits in one frame the first draws itself and the others share its
	# batch, so they make no uniform sets of their own (four each before).
	print("shader_cache_smoke: uniform sets for the 1000 hits: %d, refused %d" % [all.uniform_sets - one.uniform_sets, all.uniform_sets_refused])
	check(int(all.uniform_sets) - int(one.uniform_sets) < 200, "the hits of a batch make no uniform sets of their own (%d)" %
		(int(all.uniform_sets) - int(one.uniform_sets)))
	check(int(all.uniform_sets_refused) == 0, "every uniform set is made (%d refused)" % all.uniform_sets_refused)
	check(int(all.compiles) == int(one.compiles), "998 more ElementHits players compile no shader (%d new)" %
		(int(all.compiles) - int(one.compiles)))
	if failures == 0:
		print("SHADER CACHE SMOKE PASS")
	quit(1 if failures > 0 else 0)
