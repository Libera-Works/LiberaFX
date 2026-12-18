extends SceneTree

# #289 (docs/design/instance-tags-and-time.md): game tags and the time source of LiberaEffectPlayer.
# Three players in the shared world: "Battle.Enemy" and "Field" (quality-lod.lfxp, which draws) and "Battle" (a package
# with a Game I/O input Signal: RootGameIo.lfxp, which plays headless). LiberaGameTags.hide(["Battle"]) hides the enemy (its render roots invisible)
# while its effect time goes on; hide_and_freeze also stands its time still; show brings both back. find returns the
# matching players. stop(["Battle"], <its Signal>) sends the Signal to the listening player and stops the other at once.
# Time source: with Engine.time_scale = 0 only an ignore_time_scale player advances; with the tree paused only a
# PROCESS_MODE_ALWAYS player advances (the shared world itself always runs).
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func hidden(player: Node) -> bool:
	var shown := 0
	for child in player.get_children():
		if child is Node3D and String(child.name).begins_with("LiberaFx") and child.visible:
			shown += 1
	return shown == 0


func time_of(player: Node) -> float:
	return float(player.get_effect_time().get("effect_time", -1.0))


func spawn(file: String, tags: PackedStringArray) -> Node:
	var owner := Node3D.new()
	root.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	player.game_tags = tags
	owner.add_child(player)
	if player.play_package(FileAccess.get_file_as_bytes(file)) != 0:
		fail("%s does not play" % file)
	return player


func frames(count: int) -> void:
	for i in range(count):
		await process_frame


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	for file in ["res://quality-lod.lfxp", "res://RootGameIo.lfxp"]:
		if FileAccess.get_file_as_bytes(file).is_empty():
			push_error("FAIL: compiler fixture %s is missing" % file)
			quit(1)
			return
	var port := SubViewport.new()
	port.size = Vector2i(64, 64)
	root.add_child(port)
	var camera := Camera3D.new()
	camera.position = Vector3(0, 0, 5)
	port.add_child(camera)
	camera.make_current()

	var enemy := spawn("res://quality-lod.lfxp", PackedStringArray(["Battle.Enemy"]))
	var field := spawn("res://quality-lod.lfxp", PackedStringArray(["Field"]))
	var listener := spawn("res://RootGameIo.lfxp", PackedStringArray(["Battle"]))
	var trigger := ""
	for io in listener.get_game_io_ports():
		if io["kind_name"] == "input_signal" and trigger.is_empty():
			trigger = io["name"]
	if trigger.is_empty():
		fail("RootGameIo.lfxp exposes no input Signal")
	await frames(5)
	if hidden(enemy) or hidden(field):
		fail("players draw before any game-tag operation")

	# Hide: the simulation goes on.
	if LiberaGameTags.hide(PackedStringArray(["Battle"]), false, PackedStringArray(["Battle"])) != 0:
		fail("an excluded tag still matches")
	if LiberaGameTags.hide(PackedStringArray(["Battle"])) != 2:
		fail("hide(Battle) does not match the two Battle players")
	var before := time_of(enemy)
	await frames(5)
	if not hidden(enemy) or hidden(field):
		fail("hide(Battle) hides the wrong players: enemy %s field %s" % [hidden(enemy), hidden(field)])
	if time_of(enemy) <= before:
		fail("a hidden player's effect time stands still (%f -> %f)" % [before, time_of(enemy)])

	# Hide and freeze: no time passes.
	LiberaGameTags.hide_and_freeze(PackedStringArray(["Battle.Enemy"]))
	await frames(1)
	before = time_of(enemy)
	var field_before := time_of(field)
	await frames(5)
	if absf(time_of(enemy) - before) > 1e-9:
		fail("a frozen player's effect time moves (%f -> %f)" % [before, time_of(enemy)])
	if time_of(field) <= field_before:
		fail("freezing Battle.Enemy stops the Field player")

	# Show: visible and running again.
	if LiberaGameTags.show(PackedStringArray(["Battle", "Field"]), true) != 0:
		fail("match_all of Battle and Field matches a player")
	LiberaGameTags.show(PackedStringArray(["Battle"]))
	before = time_of(enemy)
	await frames(5)
	if hidden(enemy):
		fail("show(Battle) leaves the enemy hidden")
	if time_of(enemy) <= before:
		fail("show(Battle) leaves the enemy frozen")

	# Find.
	var found: Array = LiberaGameTags.find(PackedStringArray(["Battle"]))
	if found.size() != 2 or not found.has(enemy) or not found.has(listener):
		fail("find(Battle) returns %s" % [found])
	if LiberaGameTags.find(PackedStringArray(["Field.Boss"])).size() != 0:
		fail("a child tag query matches its parent tag")

	# Stop with a Signal name.
	var stopped: Dictionary = LiberaGameTags.stop(PackedStringArray(["Battle"]), trigger)
	if int(stopped["matched"]) != 2 or int(stopped["signalled"]) != 1 or int(stopped["killed"]) != 1:
		fail("stop(Battle, %s): %s" % [trigger, stopped])
	if enemy.is_playing():
		fail("the player without that Signal is still playing after stop")
	if not listener.is_playing():
		fail("the listening player was killed instead of signalled")
	stopped = LiberaGameTags.stop(PackedStringArray(["Battle"]), trigger)
	if int(stopped["signalled"]) != 0 or int(stopped["killed"]) != 0:
		fail("a repeated stop does something: %s" % [stopped])
	stopped = LiberaGameTags.stop(PackedStringArray(["Battle"]))
	if listener.is_playing() and int(stopped["killed"]) != 1:
		fail("an empty Signal name does not kill: %s" % [stopped])
	await frames(2)
	if listener.is_playing():
		fail("the listening player survives an empty-name stop")

	# #290: an individually paused player matches too, and what an operation does to it shows at once.
	var still := spawn("res://quality-lod.lfxp", PackedStringArray(["Cutscene"]))
	await frames(5)
	still.pause()
	if LiberaGameTags.hide(PackedStringArray(["Cutscene"])) != 1 or not hidden(still):
		fail("hide misses a paused player")
	if LiberaGameTags.show(PackedStringArray(["Cutscene"])) != 1 or hidden(still) or not still.is_paused():
		fail("show misses a paused player, or resumes it")
	if not LiberaGameTags.find(PackedStringArray(["Cutscene"])).has(still):
		fail("find misses a paused player")
	if int(LiberaGameTags.stop(PackedStringArray(["Cutscene"]))["killed"]) != 1 or still.is_playing():
		fail("stop misses a paused player")
	still.get_parent().queue_free()

	# Time source: Engine.time_scale = 0.
	var scaled := spawn("res://quality-lod.lfxp", PackedStringArray())
	var real := spawn("res://quality-lod.lfxp", PackedStringArray())
	real.ignore_time_scale = true
	await frames(3)
	Engine.time_scale = 0.0
	await frames(2)
	var scaled_before := time_of(scaled)
	var real_before := time_of(real)
	OS.delay_msec(20)
	await frames(5)
	Engine.time_scale = 1.0
	if absf(time_of(scaled) - scaled_before) > 1e-9:
		fail("time_scale 0 still advances an ordinary player")
	if time_of(real) <= real_before:
		fail("ignore_time_scale does not advance with time_scale 0")

	# Time source: a paused tree.
	scaled.process_mode = Node.PROCESS_MODE_INHERIT
	real.process_mode = Node.PROCESS_MODE_ALWAYS
	paused = true
	await frames(1)
	scaled_before = time_of(scaled)
	real_before = time_of(real)
	await frames(5)
	paused = false
	if absf(time_of(scaled) - scaled_before) > 1e-9:
		fail("a pausable player advances while the tree is paused")
	if time_of(real) <= real_before:
		fail("a PROCESS_MODE_ALWAYS player stands still while the tree is paused")

	for player in [enemy, field, listener, scaled, real]:
		player.get_parent().queue_free()
	await process_frame
	if failures == 0:
		print("game_tags_smoke: hide / hide_and_freeze / show / find / stop with a Signal name, ignore_time_scale and process_mode: PASS")
	quit(1 if failures > 0 else 0)
