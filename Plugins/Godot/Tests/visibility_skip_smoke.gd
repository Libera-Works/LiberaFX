extends SceneTree

# #135 visibility skip (docs/design/sort-order.md §4). draw-order.lfxp has two Direct Draw sprites (CPU sprite cards)
# around the owner. With the camera looking at the owner the cards build every frame; looking away, after the 2 grace
# frames their render data is skipped ("skipped (not visible)" in get_draw_visibility, draw_skips grows) while the
# simulation keeps running; looking back they build again at once. skip_unseen_draws = false always builds.
# #285: a metaball surface that reads the camera has one surface per camera and one box for the skip (per-view-metaball.lfxp:
# a ball for a camera at X >= 0, nothing below). With both cameras looking away: an empty surface of either camera keeps
# the draw building (it may appear anywhere), two balls out of view skip it.
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> void:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var bytes := FileAccess.get_file_as_bytes("res://draw-order.lfxp")
	if bytes.is_empty():
		push_error("FAIL: compiler fixture res://draw-order.lfxp is missing")
		quit(1)
		return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(160, 120)
	viewport.world_3d = World3D.new()
	root.add_child(viewport)
	var camera := Camera3D.new()
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 0.3, 10), Vector3.ZERO)
	camera.make_current()
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(bytes) != 0 or not player.is_playing():
		push_error("FAIL: draw-order.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)

	# In view.
	await frames(player, 6)
	var seen: Dictionary = player.get_render_stats()
	await frames(player, 4)
	var stats: Dictionary = player.get_render_stats()
	check(int(stats.draw_builds) - int(seen.draw_builds) >= 8, "in view: both cards build every frame (%s)" % stats)
	check(int(stats.draw_skips) == int(seen.draw_skips), "in view: nothing skipped")
	check(states(player).has("drawn") and not states(player).has("skipped (not visible)"), "in view: state drawn")

	# Out of view: the camera looks the other way.
	camera.look_at_from_position(Vector3(0, 0.3, 10), Vector3(0, 0.3, 20))
	await frames(player, 8)
	var away: Dictionary = player.get_render_stats()
	print("out of view: ", away.draw_builds, " built, ", away.draw_skips, " skipped, ", states(player))
	check(int(away.draw_skips) - int(stats.draw_skips) >= 8, "out of view: the skip count increases")
	check(int(away.draws_skipping) == 2, "out of view: both cards skipping")
	check(states(player).has("skipped (not visible)"), "out of view: state skipped (not visible)")
	# #128: the skips reach the effect statistics, with no limit (a skip is not a loss).
	var effect: Dictionary = player.get_statistics()
	var skips: Dictionary = effect.counters.visibilitySkips
	check(int(skips.value) >= 8 and String(skips.limit).is_empty(), "statistics count the skips (%s)" % skips)
	check(int(effect.advance_count) > 0 and float(effect.cpu_ms_max) >= 0.0, "statistics time the advances (%s)" % effect)
	check(int(effect.counters.cpuSpawns.value) == 0, "statistics: nothing dropped")

	# Back in view: built again in the first frame.
	camera.look_at_from_position(Vector3(0, 0.3, 10), Vector3.ZERO)
	await frames(player, 2)
	var back: Dictionary = player.get_render_stats()
	check(int(back.draws_skipping) == 0, "back in view: nothing skipping")
	check(int(back.draw_builds) - int(away.draw_builds) == 4, "back in view: both cards build at once")

	# Debug switch off: always build.
	player.skip_unseen_draws = false
	camera.look_at_from_position(Vector3(0, 0.3, 10), Vector3(0, 0.3, 20))
	await frames(player, 6)
	var forced: Dictionary = player.get_render_stats()
	check(int(forced.draw_skips) == int(back.draw_skips), "switch off: nothing skipped")
	check(int(forced.draw_builds) - int(back.draw_builds) == 12, "switch off: built every frame")

	player.stop()
	owner.queue_free()
	viewport.queue_free()
	await process_frame
	await metaball_views()
	await ribbon()
	await model()

	if failures == 0:
		print("PASS: Godot skips render data of draws outside the camera's view and resumes when seen")
		quit(0)
	else:
		push_error("FAIL: %d visibility skip checks failed" % failures)
		quit(1)


func metaball_views() -> void:
	var world := World3D.new()
	var cameras := []
	for index in 2:
		var viewport := SubViewport.new()
		viewport.size = Vector2i(160, 120)
		viewport.world_3d = world
		viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
		root.add_child(viewport)
		var camera := Camera3D.new()
		camera.far = 100.0
		viewport.add_child(camera)
		camera.make_current()
		cameras.append(camera)
	var owner := Node3D.new()
	cameras[0].get_viewport().add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(FileAccess.get_file_as_bytes("res://per-view-metaball.lfxp")) != 0 or not player.is_playing():
		check(false, "per-view-metaball.lfxp plays")
		return
	player.set_process_internal(false)
	# [camera 0's X, camera 1's X, skipped when both look away]: X >= 0 sees a ball, X < 0 an empty surface.
	for view in [[3.0, 3.0, true], [3.0, -3.0, false], [-3.0, 3.0, false], [3.0, 3.0, true]]:
		for index in 2:
			cameras[index].look_at_from_position(Vector3(view[index], 0, 6), Vector3.ZERO)
		await frames(player, 6)
		check(states(player) == ["drawn"], "metaball, cameras at X %s: in view: drawn (%s)" % [view, states(player)])
		for index in 2:
			cameras[index].look_at_from_position(Vector3(view[index], 0, 6), Vector3(view[index], 0, 20))
		await frames(player, 8)
		print("metaball, cameras at X ", view.slice(0, 2), " looking away: ", states(player))
		check(states(player) == ["skipped (not visible)" if view[2] else "drawn"],
			"metaball, cameras at X %s looking away: %s" % [view, states(player)])
	player.stop()


# #487: a CPU ribbon (a Chain that faces the camera, with a Render Graph) builds no strip while no camera sees it. A second player that
# never skips has the same strip in the first frame back: the topology went on, and nothing old is drawn.
func ribbon() -> void:
	var viewport := SubViewport.new()
	viewport.size = Vector2i(160, 120)
	viewport.world_3d = World3D.new()
	root.add_child(viewport)
	var camera := Camera3D.new()
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(3, 0.3, 10), Vector3.ZERO)
	camera.make_current()
	var players := []
	for skip in [true, false]:
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		viewport.add_child(player)
		player.seed = 7
		if player._play_package(FileAccess.get_file_as_bytes("res://per-view-chain-ribbon.lfxp")) != 0 or not player.is_playing():
			check(false, "per-view-chain-ribbon.lfxp plays")
			return
		player.set_process_internal(false)
		player.skip_unseen_draws = skip
		players.append(player)
	var step := func(count: int) -> void:
		for index in count:
			for player in players:
				player._advance(1.0 / 60.0)
			await process_frame
	await step.call(20)
	var strips := func() -> Array:
		return players.map(func(player: Variant) -> PackedFloat32Array: return player.get_topology_ribbons().vertices)
	var seen: Array = strips.call()
	check(states(players[0]) == ["drawn"] and seen[0].size() > 0 and seen[0] == seen[1], "ribbon in view: drawn (%s)" % [states(players[0])])
	camera.look_at_from_position(Vector3(3, 0.3, 10), Vector3(3, 0.3, 20))
	await step.call(6)
	var away: Array = strips.call()
	print("ribbon out of view: ", states(players[0]), ", ", away[0].size(), " and ", away[1].size(), " floats")
	check(states(players[0]) == ["skipped (not visible)"] and away[0].is_empty(), "ribbon out of view: no strip is built")
	check(states(players[1]) == ["drawn"] or states(players[1]) == ["unseen"], "ribbon, switch off: built every frame (%s)" % [states(players[1])])
	camera.look_at_from_position(Vector3(6, 4, 8), Vector3.ZERO) # from elsewhere, so the strip turns
	await step.call(1)
	var back: Array = strips.call()
	check(states(players[0]) == ["drawn"] and back[0].size() > 0 and back[0] == back[1], "ribbon back in view: the strip of this frame at once")
	check(back[0] != seen[0], "ribbon: the strip built last would be an old one")
	for player in players:
		player.stop()


# #605: an ordinary model is in the mirrored MultiMesh, because Godot's axes turn the handedness round; on a mirrored owner it is in the plain
# one. A Procedural Model is always drawn on the CPU path, also where there is compute.
func model() -> void:
	for side in [1.0, -1.0]:
		var viewport := SubViewport.new()
		viewport.size = Vector2i(160, 120)
		viewport.world_3d = World3D.new()
		root.add_child(viewport)
		var camera := Camera3D.new()
		camera.far = 100.0
		viewport.add_child(camera)
		camera.make_current()
		var owner := Node3D.new()
		owner.scale = Vector3(side, 1, 1)
		viewport.add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		owner.add_child(player)
		if player._play_package(FileAccess.get_file_as_bytes("res://surface-cpu-model-opaque.lfxp")) != 0 or not player.is_playing():
			check(false, "surface-cpu-model-opaque.lfxp plays")
			return
		player.set_process_internal(false)
		camera.look_at_from_position(Vector3(0, 2, 20), Vector3(0, 2, 0))
		await frames(player, 90)
		var seen: Dictionary = player.get_render_stats()
		check(int(seen.cpu_mirrored_model_members) > 0 if side > 0 else int(seen.cpu_mirrored_model_members) == 0,
			"model, owner %s: which MultiMesh has it (%s)" % [side, seen.cpu_mirrored_model_members])
		check(states(player) == ["drawn"] and int(seen.cpu_draws) == 1, "model, owner %s: in view: drawn (%s, %s draws)" % [side, states(player), seen.cpu_draws])
		camera.look_at_from_position(Vector3(0, 2, 20), Vector3(0, 2, 40))
		await frames(player, 8)
		var away: Dictionary = player.get_render_stats()
		print("model, owner ", side, " out of view: ", states(player), ", ", int(away.draw_builds) - int(seen.draw_builds), " of 8 built")
		check(states(player) == ["skipped (not visible)"] and int(away.draw_skips) > int(seen.draw_skips), "model, owner %s: out of view: not built" % side)
		camera.look_at_from_position(Vector3(0, 2, 20), Vector3(0, 2, 0))
		await frames(player, 1)
		var back: Dictionary = player.get_render_stats()
		check(states(player) == ["drawn"] and int(back.draw_builds) == int(away.draw_builds) + 1, "model, owner %s: built in the first frame back in view" % side)
		player.stop()
		viewport.queue_free()


func frames(player: Variant, count: int) -> void:
	for index in count:
		player._advance(1.0 / 60.0)
		await process_frame


func states(player: Variant) -> Array:
	var out := []
	for entry in player.get_draw_visibility():
		out.append(entry.state)
	return out
