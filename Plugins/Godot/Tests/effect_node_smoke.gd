extends SceneTree

# #180 Effect node. effect-node.lfxp (--effect-node-fixtures) spawns two Effect nodes of one sample effect at
# x = -1.5 and x = +1.5 from On Start. They share one template body in the package (header flag 8). Each plays as its
# own instance: both run the same CPU systems (two scopes each), both draw on their own side, and both end by themselves
# (end when idle), after which the effect itself ends and its render state is released.
# Then scope-life.lfxp (#369): the game hears the Signals of groups that begin and end in the steps that scope-life.txt says.
# Then warmup.lfxp and warmup-none.lfxp (#419): an effect with an Effect Warmup of 210 steps has as many particles as
# the same one without it has 210 steps later.
# Then host-point-sets.lfxp (#534): the births follow places that the Effect Graph reads from Point Sets, step by step
# as host-point-sets.txt says.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) ==
				GDExtensionManager.LOAD_STATUS_OK, "Production extension loads"):
			return
	var bytes := FileAccess.get_file_as_bytes(OS.get_environment("LIBERAFX_EFFECT_NODE_FIXTURE"))
	if not check(not bytes.is_empty(), "Compiler effect-node fixture exists"):
		return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(256, 128)
	viewport.transparent_bg = true
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 4.0
	camera.position.z = 10
	camera.current = true
	viewport.add_child(camera)
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if not check(player._play_package(bytes) == 0, "Effect node package starts"):
		return
	player.set_process_internal(false)
	for tick in range(6):
		if not check(player._advance(1.0 / 60.0 if tick > 0 else 0.0) == 0, "Effect node package advances"):
			return
	var statistics: Dictionary = player.get_statistics()
	var shared_scopes := 0
	for system in statistics.get("systems", []):
		shared_scopes = maxi(shared_scopes, int(system.scopes))
	if not check(shared_scopes == 2 and int(statistics.cpu_particles) > 0,
			"Both Effect nodes spawn an instance of the shared body: " + str(statistics.get("systems", []))):
		return
	var image: Image = await capture(viewport)
	var output := OS.get_environment("LIBERAFX_EFFECT_NODE_OUTPUT")
	if not output.is_empty():
		image.save_png(output.path_join("godot-effect-node.png"))
	var left := colored_pixels(image, 0, image.get_width() / 2)
	var right := colored_pixels(image, image.get_width() / 2, image.get_width())
	if not check(left > 0 and right > 0, "Each instance draws on its own side (%d left, %d right)" % [left, right]):
		return
	print("OBS: effect node instances = ", statistics.get("systems", []), ", pixels ", left, "/", right)
	for tick in range(600):
		if not player.is_playing():
			break
		if not check(player._advance(1.0 / 60.0) == 0, "The played effects finish naturally"):
			return
	if not check(not player.is_playing() and render_state_retired(player.get_render_stats()),
			"Both instances end by themselves, then the effect ends and releases its render state"):
		return
	image = await capture(viewport)
	if not check(colored_pixels(image, 0, image.get_width()) == 0, "Nothing is drawn after the end"):
		return
	player.stop()
	if not plays_scope_life(player):
		return
	player.stop()
	var without := particle_counts(player, "warmup-none", 286)
	var warmed := particle_counts(player, "warmup", 76)
	if not check(without.size() == 286 and without.max() > 0 and warmed == without.slice(210),
			"With a Warmup: %s, without it 210 steps later: %s" % [warmed, without.slice(210)]):
		return
	var folder := OS.get_environment("LIBERAFX_EFFECT_NODE_FIXTURE").get_base_dir()
	var expected := Array(FileAccess.get_file_as_string(folder.path_join("host-point-sets.txt")).split_floats(" ")).map(
			func(value: float) -> int: return int(value))
	var born := particle_counts(player, "host-point-sets", 40)
	if not check(expected.size() == 40 and born == expected,
			"Births by the Point Sets of the Effect Graph: %s, expected %s" % [born, expected]):
		return
	viewport.queue_free()
	await process_frame
	print("PASS: Godot Effect node: shared body, two instances, drawing and natural end")
	quit(0)


func plays_scope_life(player: Variant) -> bool:
	var folder := OS.get_environment("LIBERAFX_EFFECT_NODE_FIXTURE").get_base_dir()
	var fire := {}
	var hear := {}
	for line in FileAccess.get_file_as_string(folder.path_join("scope-life.txt")).split("\n", false):
		var words := line.split(" ")
		var steps: Dictionary = fire if words[0] == "fire" else hear
		steps.get_or_add(int(words[1]), []).append(words[2])
	if not check(not fire.is_empty() and not hear.is_empty(), "scope-life.txt is read"):
		return false
	var heard := []
	var listen := func(event: RefCounted) -> void:
		heard.append(event.name)
	player.signal_received.connect(listen)
	if not check(player._play_package(FileAccess.get_file_as_bytes(folder.path_join("scope-life.lfxp"))) == 0, "scope-life.lfxp plays"):
		return false
	player.set_process_internal(false)
	for step in range(91):
		for signal_name in fire.get(step, []):
			if not check(player.send_signal(signal_name) == 0, "The game sends " + signal_name):
				return false
		if not check(player._advance(1.0 / 60.0 if step > 0 else 0.0) == 0, "Step %d of scope-life advances" % step):
			return false
		var expected: Array = hear.get(step, [])
		expected.sort()
		heard.sort()
		if not check(heard == expected, "Step %d: heard %s, expected %s" % [step, heard, expected]):
			return false
		heard.clear()
	player.signal_received.disconnect(listen)
	return check(player.is_playing(), "With End automatically when idle off the effect waits")


func particle_counts(player: Variant, package: String, steps: int) -> Array:
	var folder := OS.get_environment("LIBERAFX_EFFECT_NODE_FIXTURE").get_base_dir()
	if not check(player._play_package(FileAccess.get_file_as_bytes(folder.path_join(package + ".lfxp"))) == 0, package + ".lfxp plays"):
		return []
	player.set_process_internal(false)
	var counts := []
	for step in range(steps):
		if not check(player._advance(1.0 / 60.0 if step > 0 else 0.0) == 0, "Step %d of %s advances" % [step, package]):
			return []
		counts.append(int(player.get_statistics().cpu_particles))
	player.stop()
	return counts


func capture(viewport: SubViewport) -> Image:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport")


func colored_pixels(image: Image, from_x: int, to_x: int) -> int:
	var count := 0
	for y in range(image.get_height()):
		for x in range(from_x, to_x):
			var color := image.get_pixel(x, y)
			if color.a > 0.1 and maxf(color.r, maxf(color.g, color.b)) > 0.1:
				count += 1
	return count


func render_state_retired(stats: Dictionary) -> bool:
	return not stats.has("render_server_instances") and not stats.has("allocated_cpu_particle_instances") and \
			not stats.has("cpu_multimesh_batches")


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
