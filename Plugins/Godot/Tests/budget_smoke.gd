extends SceneTree

# #233 budget (docs/design/quality-lod.md §8.3) in the shared effect world: two players of quality-lod.lfxp (draw-order
# fixtures) advance through the shared world with a profile allowing one running effect. Exactly one of them is hidden
# (its render roots invisible) and the same one stays hidden frame after frame; without budget keys (the default) or with
# budgetEffects = unlimited both draw. Two cameras (two viewports of one World3D) give the world two views. The hidden
# player builds no render data (its cards are "off", their built counters stand still) and, when the profile drops
# the budget, it draws and builds again. #386: in split screen the effect next to player 2 is the near one, however far it
# is from player 1; a camera showing another world is near nobody.
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func hidden(player: Node) -> bool:
	var roots := 0
	var shown := 0
	for child in player.get_children():
		if child is Node3D and String(child.name).begins_with("LiberaFx"):
			roots += 1
			if child.visible:
				shown += 1
	if roots == 0:
		fail("the player has no render roots")
	return shown == 0


func profile(text: String) -> String:
	var path := "user://budget_%d.lfxprofile" % text.hash()
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_string(text)
	file.close()
	return path


func view(world: World3D, x: float) -> SubViewport:
	var port := SubViewport.new()
	port.world_3d = world
	port.size = Vector2i(64, 64)
	root.add_child(port)
	var camera := Camera3D.new()
	camera.position = Vector3(x, 0, 5)
	port.add_child(camera)
	camera.make_current()
	return port


# Effects at these x in player 1's viewport. Cameras: player 1 at 0, player 2 at 40, one of another world at 15.
func split_screen(places: Array) -> Array:
	var world := World3D.new()
	var ports := [view(world, 0.0), view(world, 40.0), view(World3D.new(), 15.0)]
	for port in ports:
		port.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	var players := []
	for place in places:
		var owner := Node3D.new()
		owner.position = Vector3(place, 0, 0)
		ports[0].add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		player.set_runtime_profile(profile("[limits]\nbudgetEffects = 1\n"))
		owner.add_child(player)
		if player._play_package(FileAccess.get_file_as_bytes("res://quality-lod.lfxp")) != 0:
			fail("quality-lod.lfxp does not play")
		players.append(player)
	for frame in 10:
		await process_frame
	var states := players.map(hidden)
	for port in ports:
		port.queue_free()
	await process_frame
	return states


func built(player: Node) -> Array:
	var sums := [0, 0]
	for entry in player.get_draw_visibility():
		sums[0] += int(entry["built"])
		sums[1] += int(entry["skipped"])
	return sums


func play(text: String, frames: int, then := "", more := 0) -> Array:
	var package := FileAccess.get_file_as_bytes("res://quality-lod.lfxp")
	var world := World3D.new()
	view(world, -5.0)
	view(world, 40.0)
	var players := []
	for x in [0.0, 30.0]:
		var owner := Node3D.new()
		owner.position = Vector3(x, 0, 0)
		root.add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		player.set_runtime_profile(profile(text))
		owner.add_child(player)
		if player._play_package(package) != 0:
			fail("quality-lod.lfxp does not play")
		players.append(player)
	var states := []
	for frame in range(frames):
		await process_frame
		states.append([hidden(players[0]), hidden(players[1]), built(players[0]), built(players[1])])
	if then != "":
		for player in players:
			player.set_runtime_profile(profile(then))
		for frame in range(more):
			await process_frame
			states.append([hidden(players[0]), hidden(players[1]), built(players[0]), built(players[1])])
	for player in players:
		player.get_parent().queue_free()
	await process_frame
	return states


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if FileAccess.get_file_as_bytes("res://quality-lod.lfxp").is_empty():
		push_error("FAIL: compiler fixture res://quality-lod.lfxp is missing")
		quit(1)
		return
	var timeline: Array = await play("[limits]\nbudgetEffects = 1\n", 20, "[limits]\nbudgetEffects = unlimited\n", 10)
	var limited: Array = timeline.slice(0, 20)
	var last: Array = limited[limited.size() - 1]
	if last[0] == last[1]:
		fail("with budgetEffects = 1 exactly one player is hidden: %s" % [last])
	for frame in range(5, limited.size()):
		if limited[frame][0] != last[0] or limited[frame][1] != last[1]:
			fail("the hidden player changes at frame %d: %s" % [frame, limited[frame]])
			break
	var gone := 0 if last[0] else 1
	var kept := 1 - gone
	if limited[19][2 + gone][0] != limited[8][2 + gone][0]:
		fail("the hidden player still builds render data: built %d -> %d" % [limited[8][2 + gone][0], limited[19][2 + gone][0]])
	if limited[19][2 + gone][1] <= limited[8][2 + gone][1]:
		fail("the hidden player's cards are not off: skipped %d -> %d" % [limited[8][2 + gone][1], limited[19][2 + gone][1]])
	if limited[19][2 + kept][0] <= limited[8][2 + kept][0]:
		fail("the running player builds no render data")
	var back: Array = timeline[timeline.size() - 1]
	if back[gone]:
		fail("without the budget the hidden player does not come back")
	if back[2 + gone][0] <= limited[19][2 + gone][0]:
		fail("the player that comes back does not build again: built %d -> %d" % [limited[19][2 + gone][0], back[2 + gone][0]])
	for text in ["[profile]\nname = Desktop\n", "[limits]\nbudgetEffects = unlimited\n"]:
		var free: Array = await play(text, 10)
		for states in free:
			if states[0] or states[1]:
				fail("without a budget both players draw (%s)" % text.replace("\n", " "))
				break
	var split: Array = await split_screen([15.0, 41.0])
	if split != [true, false]:
		fail("split screen: the effect next to player 2 draws, the one between both (near only the other world's camera) is hidden: %s" % [split])
	if failures == 0:
		print("budget_smoke: one running effect under budgetEffects = 1 (the hidden one builds nothing, then comes back), both without a budget: PASS")
	quit(1 if failures > 0 else 0)
