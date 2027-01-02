extends SceneTree

# #265 draw batching (docs/design/draw-batching.md): CPU sprites drawn through the GPU sprite chain by the players of
# one shared effect world share one instance per batch key. Several fountains (Procedural Material whose colour is
# each particle's colour, so the picture depends on the per-particle values the batch uploads) and compositions
# (default material, atlas flipbook, parts) advance together (advance_together: the shared world, fixed 1/60 s
# steps). Both fixtures simulate in world space, so a turned owner changes nothing the batch keys on: the turned
# fountain joins the others and must still draw exactly as it does alone. The compositions draw at the world origin;
# no fountain covers that spot, so the order between the two batches (each sorts by its centroid) cannot change the
# picture. Checks:
# - with batching on the world draws batches holding every fountain and composition, and the renderers' statistics
#   count each batch once (cpu_sprite_batches), and no member draws alone (cpu_sprite_gpu_draws does not grow);
# - #300: three fountains whose material's colour is their own local time, started at different steps, one at half speed,
#   share one batch; the picture also equals the one whose time is a material parameter, where they cannot batch;
# - the picture with batching on equals the picture of the same particles with batching off (each effect alone:
#   segment parity, far-to-near order);
# - two fountains whose material changes in every frame stay one batch and show the values of now;
# - once every particle of two bursts is dead no batch is left, though both effects still play;
# - two bursts that draw into a render target slot have no batch (Core: draw::mayShareBatch);
# - Compatibility (no RenderingDevice): nothing batches and the sprites still draw.
const ATLAS := "/Game/LiberaTests/ParticleSpriteAtlas.ParticleSpriteAtlas"
var failures := 0
var atlas_texture: ImageTexture


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func load_fixture(player: Variant, name: String) -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	if not check(not bytes.is_empty(), "%s: fixture is missing" % name):
		return false
	# One texture for every player: the compositions' materials then agree (a texture is compared by identity).
	if atlas_texture == null:
		var atlas := Image.load_from_file(ProjectSettings.globalize_path("res://atlas.png"))
		if atlas != null and not atlas.is_empty():
			atlas_texture = ImageTexture.create_from_image(atlas)
	if atlas_texture != null:
		player.set_texture_binding(ATLAS, atlas_texture)
	return check(player._play_package(bytes) == 0, "%s: plays" % name)


# The GPU sprite draws the players' renderers made alone, plus the batches they hold now (cpu_sprite_gpu_draws).
func gpu_draws(players: Array) -> int:
	var total := 0
	for player in players:
		total += int(player.get_render_stats().get("cpu_sprite_gpu_draws", 0))
	return total


func picture() -> Image:
	await RenderingServer.frame_post_draw
	return root.get_texture().get_image()


# Pixels that differ by more than 3/255 in any channel, and the largest difference.
func compare(a: Image, b: Image) -> Dictionary:
	var differing := 0
	var worst := 0.0
	for y in range(0, a.get_height(), 2):
		for x in range(0, a.get_width(), 2):
			var p := a.get_pixel(x, y)
			var q := b.get_pixel(x, y)
			var d: float = max(max(abs(p.r - q.r), abs(p.g - q.g)), abs(p.b - q.b))
			worst = max(worst, d)
			if d > 3.0 / 255.0:
				differing += 1
	return {"differing": differing, "worst": worst, "samples": (a.get_width() / 2) * (a.get_height() / 2)}


func lit(image: Image) -> int:
	var count := 0
	for y in range(0, image.get_height(), 4):
		for x in range(0, image.get_width(), 4):
			if image.get_pixel(x, y).get_luminance() > 0.05:
				count += 1
	return count


# Two one-shot effects (the DistortionShockwave sample: one particle of about 1.2 s) share a batch when they draw into the picture, and
# none when they draw into the slot "Distortion", as the sample does; once every particle is dead, while the effects still play, no
# batch is left that would go on drawing the last ones.
func dead_particles(fixture: String, batched: bool) -> void:
	var players: Array = []
	for x in [-2.0, 2.0]:
		var holder := Node3D.new()
		holder.position = Vector3(x, 0, 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if not load_fixture(player, fixture):
			return
		player.set_process_internal(false)
		players.append(player)
	players[0]._test_set_draw_batching(true)
	for step in range(120):
		players[0]._advance_together([players[1]], 1.0 / 60.0)
		await process_frame
		if step != 30 and step != 110: # the next ring comes after two seconds
			continue
		var batching: Dictionary = players[0]._test_draw_batching()
		print("OBS %s, step %d: %s batches, %s members" % [fixture, step, str(batching.batches), str(batching.members)])
		check(players[0].is_playing() and players[1].is_playing(), "the bursts still play")
		if step == 30:
			check(int(batching.batches) == (1 if batched else 0) and int(batching.members) == (2 if batched else 0),
				"two bursts of %s: %s" % [fixture, "one batch" if batched else "no batch"])
		else:
			check(int(batching.batches) == 0, "no batch is left once every particle is dead (%s)" % str(batching.batches))
	for player in players:
		player.stop()
		player.get_parent().queue_free()
	await process_frame


# #574: two fountains of one age whose material gets another time in every frame. They stay one batch, and the batch shows the
# time of now, not the one that it was made with.
func changing_material() -> void:
	var players: Array = []
	for x in [-3.0, 3.0]:
		var holder := Node3D.new()
		holder.position = Vector3(x, 0, 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if not load_fixture(player, "engine-fountain-time-1k"):
			return
		player.set_process_internal(false)
		players.append(player)
	players[0]._test_set_draw_batching(true)
	players[0]._test_set_time_per_particle(false)
	for step in range(80):
		players[0]._advance_together([players[1]], 1.0 / 60.0)
		await process_frame
	var batching: Dictionary = players[0]._test_draw_batching()
	check(int(batching.batches) == 1 and int(batching.members) == 2, "a material that changes in every frame: one batch (%s)" % batching)
	var on := await picture()
	players[0]._test_set_draw_batching(false)
	players[0]._advance_together([players[1]], 0.0)
	await process_frame
	var off := await picture()
	var difference := compare(on, off)
	print("OBS a material that changes in every frame, on vs off: %s (lit %d)" % [difference, lit(off)])
	check(lit(off) > 20, "the fountains draw")
	check(int(difference.differing) * 1000 <= int(difference.samples), "the batch shows the values of now (%s)" % difference)
	players[0]._test_set_draw_batching(true)
	players[0]._test_set_time_per_particle(true)
	for player in players:
		player.stop()
		player.get_parent().queue_free()
	await process_frame


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var compatibility := RenderingServer.get_rendering_device() == null
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 4, 16), Vector3(0, 1, 0))
	camera.make_current()
	# Fountains along x and in depth (z), one turned; compositions beside them.
	var layout := [
		["engine-fountain-particle-color-1k", Vector3(-4, 0, 0), 0.0],
		["engine-fountain-particle-color-1k", Vector3(0, 0, -3), 0.0],
		["engine-fountain-particle-color-1k", Vector3(4, 0, 0), 0.0],
		["engine-fountain-particle-color-1k", Vector3(2.5, 0, 5), 0.0],
		["engine-fountain-particle-color-1k", Vector3(-6, 0, -6), 0.7],
		["cpu-composition", Vector3(-2, 2, 1), 0.0],
		["cpu-composition", Vector3(2, 2, 3), 0.0],
	]
	var players: Array = []
	for entry in layout:
		# Compatibility has no Procedural Material: the compositions alone.
		if compatibility and entry[0] != "cpu-composition":
			continue
		# The player follows its parent's transform (the effect's owner).
		var holder := Node3D.new()
		holder.position = entry[1]
		holder.rotation = Vector3(0, entry[2], 0)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if not load_fixture(player, entry[0]):
			quit(1)
			return
		player.set_process_internal(false) # after play_package, which turns processing on: only advance_together steps
		players.append(player)
	var others: Array = players.slice(1)
	players[0]._test_set_draw_batching(true)
	var alone_before := 0
	var late := [[1, Vector3(-9, 0, 2)], [25, Vector3(-8, 4, -4)], [50, Vector3(9, 0, 2)]]
	for step in range(80):
		for entry in late:
			if compatibility or entry[0] != step:
				continue
			var holder := Node3D.new()
			holder.position = entry[1]
			root.add_child(holder)
			var player: Variant = ClassDB.instantiate("LiberaFxEffect")
			holder.add_child(player)
			if not load_fixture(player, "engine-fountain-time-1k"):
				quit(1)
				return
			player.set_process_internal(false)
			if step == 25:
				player.set_time_scale(0.5)
			players.append(player)
			others.append(player)
		if step == 70:
			alone_before = gpu_draws(players)
		if players[0]._advance_together(others, 1.0 / 60.0) != 0:
			check(false, "advances together")
			break
		await process_frame
	var batching: Dictionary = players[0]._test_draw_batching()
	print("OBS batching on: %s" % batching)
	var on := await picture()
	on.save_png(ProjectSettings.globalize_path("res://batching_on.png"))
	var batches := 0
	var draws := 0
	for player in players:
		var stats: Dictionary = player.get_render_stats()
		batches += int(stats.get("cpu_sprite_batches", 0))
		draws += int(stats.get("cpu_sprite_gpu_draws", 0))
	print("OBS statistics: batches=%d gpu draws=%d" % [batches, draws])
	if compatibility:
		check(int(batching.get("batches", -1)) == 0, "Compatibility: nothing batches (%s)" % batching)
		check(lit(on) > 20, "Compatibility: the sprites draw (%d lit samples)" % lit(on))
	else:
		# One batch of the fountains (the turned one too), one of the compositions and one of the fountains that read
		# their local time, whatever their ages (#300); every effect drawn by a batch.
		check(int(batching.get("batches", 0)) == 3, "three batches (%s)" % batching)
		check(int(batching.get("members", 0)) == players.size(), "every draw in a batch (%s)" % batching)
		check(batches == int(batching.get("batches", 0)), "each batch counted once (%d)" % batches)
		check(draws == alone_before, "batched members draw nothing alone (%d GPU draws, %d ten steps before)" % [draws, alone_before])
		# The same particles drawn alone: a zero step re-renders without simulating.
		players[0]._test_set_draw_batching(false)
		players[0]._advance_together(others, 0.0)
		await process_frame
		var off := await picture()
		off.save_png(ProjectSettings.globalize_path("res://batching_off.png"))
		var after: Dictionary = players[0]._test_draw_batching()
		check(int(after.get("batches", -1)) == 0, "batching off leaves no batch (%s)" % after)
		var difference := compare(on, off)
		print("OBS on vs off: %s (lit %d)" % [difference, lit(off)])
		check(lit(off) > 20, "the effects draw (%d lit samples)" % lit(off))
		check(int(difference.differing) * 1000 <= int(difference.samples),
				"batched picture equals the picture drawn alone (%s)" % difference)
		# Back on: the batches return (the first frame only enrols the members, which draw themselves; the next one batches).
		players[0]._test_set_draw_batching(true)
		for step in 2:
			players[0]._advance_together(others, 0.0)
			await process_frame
		var again := await picture()
		check(int(players[0]._test_draw_batching().get("batches", 0)) == 3, "batches return")
		var back := compare(on, again)
		check(int(back.differing) * 1000 <= int(back.samples), "batched again equals the first picture (%s)" % back)
		# The time as a material parameter: each age its own material, the same picture.
		players[0]._test_set_time_per_particle(false)
		for step in 2:
			players[0]._advance_together(others, 0.0)
			await process_frame
		var reference := await picture()
		reference.save_png(ProjectSettings.globalize_path("res://batching_time_parameter.png"))
		check(int(players[0]._test_draw_batching().get("batches", 0)) == 2, "the time in the material keeps the ages apart")
		var own_time := compare(on, reference)
		print("OBS time per particle vs in the material: %s" % own_time)
		check(int(own_time.differing) * 1000 <= int(own_time.samples), "each effect shows its own time (%s)" % own_time)
		players[0]._test_set_time_per_particle(true)
	for player in players:
		player.stop()
		player.queue_free()
	await process_frame
	if not compatibility:
		await dead_particles("ShockwaveInPicture", true)
		await dead_particles("DistortionShockwave", false)
		await changing_material()
	if failures == 0:
		print("PASS: draw batching (%s)" % ("Compatibility, nothing batches" if compatibility else "pictures match"))
	quit(0 if failures == 0 else 1)
