extends SceneTree

# #304: starting a GPU particle player makes no compute shader and no pipeline that another player already made. Counts,
# with the test hook _test_shader_cache ("programs": compute shaders with their pipeline made since the process started,
# "programs_reused": requests that got one of those), instead of relying on time:
# - five players of one package: the first makes the programs, the other four make none;
# - every player stopped and freed, then a new one: none (the programs outlive the last player), and it draws the same
#   picture as the first (both advanced by hand, compared pixel for pixel);
# - packages with CPU particles only, a sprite (two players, so their draws share a batch) and a model: prewarm
#   makes the programs Godot draws them with, so playing and drawing them makes none;
# - a package with a GPU ribbon: prewarm makes the programs it adds, so its first player makes none.
# Needs a RenderingDevice: run windowed (not --headless).
const PLAYERS := 5
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func counts(player: Variant) -> Dictionary:
	return player.call("_test_shader_cache")


func add_player() -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	return player


func play(player: Variant, bytes: PackedByteArray, label: String) -> void:
	check(player._play_package(bytes) == 0, "%s plays: %s" % [label, player.get_gpu_error()])
	player.set_process_internal(false) # advanced by hand


# 60 manual advances of 1/60 s, then the drawn frame.
func picture(player: Variant) -> Image:
	for frame in 60:
		check(player._advance(1.0 / 60.0) == 0, "advance: " + player.get_gpu_error())
		await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "root")


func lit_pixels(image: Image) -> int:
	var lit := 0
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			if image.get_pixel(x, y).get_luminance() > 0.2:
				lit += 1
	return lit


# A package with CPU particles only: every program its draws need is made by prewarm.
func cpu_only(name: String, mesh: Mesh) -> void:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	if not check(not bytes.is_empty(), name + ": the fixture is staged"):
		return
	var players := [add_player(), add_player()]
	var before := counts(players[0])
	for player in players:
		if mesh != null:
			player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", mesh)
	players[0].package = package_of(bytes)
	check(players[0].prewarm() == 0, name + " prewarms")
	var prepared := counts(players[0])
	for player in players: # processed by the shared world, whose draws share a batch
		check(player._play_package(bytes) == 0, "%s plays: %s" % [name, player.get_gpu_error()])
	for frame in 40:
		await process_frame
	var stats: Dictionary = players[0].get_render_stats()
	var drawn := int(stats.get("cpu_sprite_gpu_draws", 0)) + int(stats.get("cpu_model_gpu_draws", 0))
	var played := counts(players[0])
	print("gpu_start_programs_smoke: %s: %d programs by prewarm, %d by two players (%d GPU draws)" %
		[name, int(prepared.programs) - int(before.programs), int(played.programs) - int(prepared.programs), drawn])
	check(drawn > 0, name + " draws through the GPU chain")
	check(int(prepared.programs) > int(before.programs), name + ": prewarm makes the programs its CPU particles draw with")
	check(int(played.programs) == int(prepared.programs), name + ": playing and drawing it then makes none")
	for player in players:
		player.stop()
		player.queue_free()
	for frame in 3:
		await process_frame


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var model := FileAccess.get_file_as_bytes("res://gpu-procedural-model.lfxp")
	var ribbon := FileAccess.get_file_as_bytes("res://per-view-gpu-ribbon.lfxp")
	if not check(not model.is_empty() and not ribbon.is_empty(), "fixtures are staged"):
		quit(1)
		return
	RenderingServer.set_default_clear_color(Color.BLACK)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()

	# First, while no program of the GPU packages below exists yet.
	await cpu_only("engine-fountain-sim-1k", null)
	await cpu_only("direct-model", BoxMesh.new())

	var first: Variant = add_player()
	var none := counts(first)
	play(first, model, "player 1")
	var one := counts(first)
	check(int(one.programs) > int(none.programs), "the first player makes the programs (%d)" % int(one.programs))
	var first_image: Image = await picture(first)
	var drawn := counts(first)
	check(lit_pixels(first_image) > 100, "the first player draws (%d lit pixels)" % lit_pixels(first_image))
	var players := [first]
	while players.size() < PLAYERS:
		var player: Variant = add_player()
		play(player, model, "player %d" % (players.size() + 1))
		players.append(player)
	for frame in 5:
		for player in players:
			check(player._advance(1.0 / 60.0) == 0, "advance together: " + player.get_gpu_error())
		await process_frame
	var all := counts(first)
	print("gpu_start_programs_smoke: programs %d by the first player, %d after it drew, %d after %d players; reused %d -> %d" %
		[int(one.programs) - int(none.programs), drawn.programs, all.programs, PLAYERS, drawn.programs_reused, all.programs_reused])
	check(int(all.programs) == int(drawn.programs), "%d more players of the package make no program (%d new)" %
		[PLAYERS - 1, int(all.programs) - int(drawn.programs)])
	check(int(all.compiles) == int(drawn.compiles), "and compile no shader")
	check(int(all.programs_reused) > int(drawn.programs_reused), "they reuse the first player's programs")

	for player in players:
		player.stop()
		player.queue_free()
	for frame in 5:
		await process_frame
	var again: Variant = add_player()
	play(again, model, "a player after every other one is gone")
	var again_image: Image = await picture(again)
	var later := counts(again)
	check(int(later.programs) == int(all.programs), "the programs outlive the last player (%d new)" %
		(int(later.programs) - int(all.programs)))
	check(first_image.get_data() == again_image.get_data(), "it draws the same picture as the first player (%d vs %d lit pixels)" %
		[lit_pixels(again_image), lit_pixels(first_image)])
	again.stop()
	again.queue_free()

	var warmed: Variant = add_player()
	warmed.package = package_of(ribbon)
	check(warmed.prewarm() == 0, "the ribbon package prewarms")
	var prepared := counts(warmed)
	play(warmed, ribbon, "the prewarmed ribbon player")
	for frame in 30:
		check(warmed._advance(1.0 / 60.0) == 0, "ribbon advance: " + warmed.get_gpu_error())
		await process_frame
	var played := counts(warmed)
	print("gpu_start_programs_smoke: ribbon package: %d programs by prewarm, %d by its first player" %
		[int(prepared.programs) - int(later.programs), int(played.programs) - int(prepared.programs)])
	check(int(prepared.programs) > int(later.programs), "prewarm makes the programs the ribbon package adds")
	check(int(played.programs) == int(prepared.programs), "its first player then makes none")
	warmed.stop()
	warmed.queue_free()
	await process_frame
	if failures == 0:
		print("GPU START PROGRAMS SMOKE PASS")
	quit(1 if failures > 0 else 0)


func package_of(bytes: PackedByteArray) -> Resource:
	var package: Resource = load("res://liberafx_package.gd").new()
	package.package_bytes = bytes
	return package
