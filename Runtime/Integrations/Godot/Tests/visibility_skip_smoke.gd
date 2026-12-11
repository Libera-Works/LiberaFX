extends SceneTree

# #135 visibility skip (docs/design/sort-order.md §4). draw-order.lfxp has two Direct Draw sprites (CPU sprite cards)
# around the owner. With the camera looking at the owner the cards build every frame; looking away, after the 2 grace
# frames their render data is skipped ("skipped (not visible)" in get_draw_visibility, draw_skips grows) while the
# simulation keeps running; looking back they build again at once. skip_unseen_draws = false always builds.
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
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	owner.add_child(player)
	if player.play_package(bytes) != 0 or not player.is_playing():
		push_error("FAIL: draw-order.lfxp does not play")
		quit(1)
		return
	player.set_process(false)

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
	var effect: Dictionary = player.get_effect_statistics()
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

	if failures == 0:
		print("PASS: Godot skips render data of draws outside the camera's view and resumes when seen")
		quit(0)
	else:
		push_error("FAIL: %d visibility skip checks failed" % failures)
		quit(1)


func frames(player: Variant, count: int) -> void:
	for index in count:
		player.advance(1.0 / 60.0)
		await process_frame


func states(player: Variant) -> Array:
	var out := []
	for entry in player.get_draw_visibility():
		out.append(entry.state)
	return out
