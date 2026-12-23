extends SceneTree


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension loaded"):
			return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	if not check(player != null, "Effect player registered"):
		return
	root.add_child(player)
	player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new())
	var preview: Variant = load("res://liberafx_package_preview.gd").new()
	preview.initialize(player)
	var package := FileAccess.get_file_as_bytes("res://adapter.lfxp")
	var identities: Variant = JSON.parse_string(FileAccess.get_file_as_string("res://adapter.ids.json"))
	if not check(identities is Dictionary and identities.has("rootSignalNodeId"),
			"Root Signal identity is available for Editor Send"):
		return
	# #146: the game's LIBERA FX tier is a global the game sets; out-of-range values mean "not provided".
	LiberaFxQuality.set_tier(9)
	if not check(LiberaFxQuality.get_tier() == -1, "An out-of-range game tier reads as not provided"):
		return
	LiberaFxQuality.set_tier(3)
	if not check(LiberaFxQuality.get_tier() == 3, "The game's tier is kept"):
		return
	LiberaFxQuality.set_tier(-1)
	# #145: the editor's tier arrives before the program, so the first spawns already run at it.
	var own_tier: int = player.get("quality_tier_override")
	var quality := JSON.stringify({"type": "preview_quality", "tier": 0}).to_utf8_buffer()
	if not check(preview.consume(control_frame(quality))["result"] == 0, "Quality before the program is kept"):
		return
	if not check(preview.consume(frame(1, 1, 0, 0.1, package))["result"] == 0 and preview.tick() == 0,
			"Compiled preview package plays at the editor time"):
		return
	if not check(int(player.get("quality_tier_override")) == 0, "The program starts at the tier sent before it"):
		return
	# #146/#185 the editor's LOD distance: set while previewing, Auto with -1, the game's value back on close.
	LiberaFxQuality.set_lod_distance(7.0)
	var lod := JSON.stringify({"type": "preview_lod_distance", "distance": 35}).to_utf8_buffer()
	if not check(preview.consume(control_frame(lod))["result"] == 0 and is_equal_approx(LiberaFxQuality.get_lod_distance(), 35.0),
			"The editor's LOD distance applies"):
		return
	var bad_lod := JSON.stringify({"type": "preview_lod_distance", "distance": -5}).to_utf8_buffer()
	if not check(preview.consume(control_frame(bad_lod))["result"] != 0, "A negative LOD distance other than -1 is refused"):
		return
	var auto_lod := JSON.stringify({"type": "preview_lod_distance", "distance": -1}).to_utf8_buffer()
	if not check(preview.consume(control_frame(auto_lod))["result"] == 0 and is_equal_approx(LiberaFxQuality.get_lod_distance(), 7.0),
			"Auto gives the game's LOD distance back"):
		return
	preview.consume(control_frame(lod))
	if not check(player.get_node_or_null("LiberaFxRootScope") != null, "Preview rendered the root scene"):
		return
	var mismatched_delta := JSON.stringify({"type": "parameter_delta", "sequence": 3, "updates": []}).to_utf8_buffer()
	if not check(preview.consume(frame(5, 2, 1, 0.1, mismatched_delta))["result"] != 0,
			"Parameter delta payload sequence must match its frame sequence"):
		return
	if not check(preview.consume(frame(2, 3, 2, 0.2))["resync"], "Missing delta requests resync"):
		return
	var generation: int = player.get_playback_generation()
	if not check(preview.consume(frame(2, 2, 1, 0.0))["result"] == 0 and preview.tick() == 0
			and player.get_playback_generation() != generation, "Backward seek restarts the native package"):
		return
	var signal_payload := JSON.stringify({"type": "godot_preview_signals", "sequence": "3",
			"timeSeconds": 0.0, "baseSequence": "0",
			"requests": [{"sequence": "1", "nodeId": identities["rootSignalNodeId"]}]}).to_utf8_buffer()
	var send_result: Dictionary = preview.consume(control_frame(signal_payload))
	if not check(send_result["result"] == 0 and preview.tick() == 0,
			"Editor Send packet dispatches the authored root Signal through the Godot package player: %s" %
			preview.error):
		return
	# #145: Editor Send is a control frame outside the frame sequence; playback still builds on frame 2.
	var after_send: Dictionary = preview.consume(frame(2, 4, 2, 0.05))
	if not check(after_send["result"] == 0 and not after_send["resync"] and preview.tick() == 0,
			"Playback after Editor Send continues from the last frame: %s" % after_send):
		return
	# #179 preview motion: three owner matrices -> the player plus two copies of the same package at the same time,
	# each placed by its own matrix (the second turned a quarter around Y).
	var turned := [0.0, 0.0, 1.0, 2.0, 0.0, 1.0, 0.0, 0.5, -1.0, 0.0, 0.0, -3.0, 0.0, 0.0, 0.0, 1.0]
	var moved := [1.0, 0.0, 0.0, -1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]
	var lanes: Array = []
	lanes.append_array(moved)
	lanes.append_array(turned)
	lanes.append_array(moved)
	var motion := JSON.stringify({"type": "preview_motion", "matrices": lanes}).to_utf8_buffer()
	if not check(preview.consume(control_frame(motion))["result"] == 0 and preview.tick() == 0,
			"Preview motion with three instances is accepted: %s" % preview.error):
		return
	var copies: Array = preview.get_copies()
	if not check(copies.size() == 2 and same_time(copies, player),
			"Two copies play the same package at the same time"):
		return
	var placed: Transform3D = copies[0].get_preview_transform()
	if not check(is_equal_approx(player.get_preview_transform().origin.x, -1.0)
			and is_equal_approx(placed.origin.x, 2.0) and is_equal_approx(placed.origin.y, 0.5)
			and is_equal_approx(absf(placed.origin.z), 3.0) and is_equal_approx(placed.basis.determinant(), 1.0)
			and is_zero_approx(placed.basis.x.x) and is_equal_approx(absf(placed.basis.x.z), 1.0),
			"Every instance gets its own matrix, rotation included: %s" % placed):
		return
	if not check(preview.consume(frame(2, 5, 4, 0.3))["result"] == 0 and preview.tick() == 0
			and same_time(copies, player), "The copies follow the editor time"):
		return
	# #250: two preview states that arrive in one engine frame (Game FPS 120) play as two frames of 1/120 s each,
	# not one merged advance of 1/60 s.
	var advances := int(player.get_statistics()["advance_count"])
	if not check(preview.consume(frame(2, 6, 5, 0.3 + 1.0 / 120.0))["result"] == 0
			and preview.consume(frame(2, 7, 6, 0.3 + 2.0 / 120.0))["result"] == 0 and preview.tick() == 0,
			"Two preview states in one engine frame"):
		return
	advances = int(player.get_statistics()["advance_count"]) - advances
	if not check(is_equal_approx(player.get_effect_time(), 0.3 + 2.0 / 120.0) and advances == 2,
			"Each preview state is its own advance: %d to %f s" % [advances, player.get_effect_time()]):
		return
	lanes = moved.duplicate()
	if not check(preview.consume(control_frame(JSON.stringify({"type": "preview_motion", "matrices": lanes}).to_utf8_buffer()))["result"] == 0
			and preview.get_copies().is_empty(), "One matrix removes the copies"):
		return
	preview.close()
	if not check(not player.is_playing(), "Preview detaches its package"):
		return
	if not check(int(player.get("quality_tier_override")) == own_tier, "Closing the preview gives the player its own tier back"):
		return
	if not check(is_equal_approx(LiberaFxQuality.get_lod_distance(), 7.0), "Closing the preview gives the game's LOD distance back"):
		return
	LiberaFxQuality.set_lod_distance(-1)
	var wind_error := preview_copies_share_world_fields()
	if not check(wind_error.is_empty(), "Preview copies write and read World Fields together: " + wind_error):
		return
	var linger_error := preview_restart_forgets_the_wind()
	if not check(linger_error.is_empty(), "A preview that starts over does not feel the wind of its last run: " + linger_error):
		return
	# A package that names a Godot resource by res:// path (a mapped Godot export) previews without bindings:
	# the dock preview loads and binds it. Here the cube identity is swapped for a same-length res:// mesh.
	const MESH_PATH := "res://liberafx_preview_c.tres"
	if not check(ResourceSaver.save(BoxMesh.new(), MESH_PATH) == OK, "Save the res:// mesh"):
		return
	var mapped := package.duplicate()
	var cube := "/Engine/BasicShapes/Cube.Cube".to_utf8_buffer()
	var replacement := MESH_PATH.to_utf8_buffer()
	var swapped := 0
	for index in range(mapped.size() - cube.size()):
		if mapped.slice(index, index + cube.size()) == cube:
			for offset in cube.size():
				mapped[index + offset] = replacement[offset]
			swapped += 1
	var bare: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(bare)
	var mapped_preview: Variant = load("res://liberafx_package_preview.gd").new()
	mapped_preview.initialize(bare)
	var mapped_result: Dictionary = mapped_preview.consume(frame(1, 1, 0, 0.1, mapped))
	var mapped_ok: bool = swapped > 0 and mapped_result["result"] == 0 and mapped_preview.tick() == 0 			and bare.get_render_stats().get("cpu_multimesh_batches", 0) >= 1
	mapped_preview.close()
	DirAccess.remove_absolute(ProjectSettings.globalize_path(MESH_PATH))
	if not check(mapped_ok, "The preview binds the package's res:// resources (%d swapped): %s" % [swapped, mapped_result]):
		return
	print("PASS: Godot package preview scene, quality before program, seek, resync, Editor Send then playback, preview motion instances sharing World Fields and res:// resources")
	quit(0)


# #179: preview copies are real instances in the tree's shared world. preview-wind.lfxp publishes an always-on box
# of wind (+y at 3, half size 10 m) tagged Libera.Wind, and its Leaf particles read every Libera.Wind Field, their own
# effect's included: one instance reads 3, two instances placed 2 m apart read both winds (6) in each instance.
func preview_copies_share_world_fields() -> String:
	var bytes := FileAccess.get_file_as_bytes("res://preview-wind.lfxp")
	var leaf := FileAccess.get_file_as_string("res://preview-wind.txt").strip_edges()
	if bytes.is_empty() or leaf.is_empty():
		return "preview-wind fixture missing"
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	var wind_preview: Variant = load("res://liberafx_package_preview.gd").new()
	wind_preview.initialize(player)
	var result := ""
	if wind_preview.consume(frame(1, 1, 0, 0.1, bytes))["result"] != 0 or wind_preview.tick() != 0:
		result = "one instance did not play: " + wind_preview.error
	var alone := wind_y(player, leaf)
	print("OBS: preview wind, one instance ", alone)
	if result.is_empty() and not is_equal_approx(alone, 3.0):
		result = "one instance reads %s, not its own 3" % alone
	var apart := [1.0, 0.0, 0.0, -1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0,
			1.0, 0.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]
	if result.is_empty() and (wind_preview.consume(control_frame(JSON.stringify(
			{"type": "preview_motion", "matrices": apart}).to_utf8_buffer()))["result"] != 0 or wind_preview.tick() != 0):
		result = "two instances were refused: " + wind_preview.error
	if result.is_empty():
		var copies: Array = wind_preview.get_copies()
		var both := [wind_y(player, leaf), wind_y(copies[0], leaf) if copies.size() == 1 else -1.0]
		print("OBS: preview wind, two instances ", both)
		if not same_time(copies, player) or not is_equal_approx(both[0], 6.0) or not is_equal_approx(both[1], 6.0):
			result = "two instances read %s, not both winds (6)" % [both]
	wind_preview.close()
	holder.queue_free()
	return result


# #187: preview-linger.lfxp is the wind of preview-wind.lfxp with Linger 5 s. Played for 0.1 s, sought back and played
# for 0.1 s again, the particle must read the same wind; with the wind of the first run still in the air it reads more.
func preview_restart_forgets_the_wind() -> String:
	var bytes := FileAccess.get_file_as_bytes("res://preview-linger.lfxp")
	var leaf := FileAccess.get_file_as_string("res://preview-linger.txt").strip_edges()
	if bytes.is_empty() or leaf.is_empty():
		return "preview-linger fixture missing"
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	var preview: Variant = load("res://liberafx_package_preview.gd").new()
	preview.initialize(player)
	var result := ""
	if preview.consume(frame(1, 1, 0, 0.1, bytes))["result"] != 0 or not play_to_target(preview):
		result = "the first run did not play: " + preview.error
	var first := wind_y(player, leaf)
	if result.is_empty() and (preview.consume(frame(2, 2, 1, 0.0))["result"] != 0 or not play_to_target(preview)
			or preview.consume(frame(2, 3, 2, 0.1))["result"] != 0 or not play_to_target(preview)):
		result = "the second run did not play: " + preview.error
	var second := wind_y(player, leaf)
	print("OBS: preview wind with Linger, first run ", first, ", second run ", second)
	if result.is_empty() and not first > 3.0:
		result = "the first run reads %s: no lingering wind to forget" % first
	if result.is_empty() and not is_equal_approx(first, second):
		result = "the first run reads %s, the second %s" % [first, second]
	preview.close()
	holder.queue_free()
	return result


# A tick stops early when its time budget is used up.
func play_to_target(preview: Variant) -> bool:
	for attempt in range(100):
		if preview.tick() != 0:
			return false
		if not preview.is_seeking():
			return true
	return false


# The wind (force y) the Leaf particle 1 recorded in its colour (g).
func wind_y(player: Node, system: String) -> float:
	var values: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
	for index in range(0, values.size(), 10):
		if int(values[index]) == 1:
			return values[index + 5]
	return -1.0


func frame(kind: int, sequence: int, baseline: int, time: float,
		payload := PackedByteArray()) -> PackedByteArray:
	var bytes := "LFXP".to_utf8_buffer()
	bytes.resize(48)
	bytes.encode_u16(4, 1)
	bytes.encode_u16(6, kind)
	bytes.encode_u64(8, sequence)
	bytes.encode_u64(16, baseline)
	bytes.encode_double(24, time)
	bytes.encode_double(32, 1.0)
	bytes.encode_u32(44, payload.size())
	bytes.append_array(payload)
	return bytes


func control_frame(payload: PackedByteArray) -> PackedByteArray:
	var bytes := "LFXP".to_utf8_buffer()
	bytes.resize(48)
	bytes.encode_u16(4, 1)
	bytes.encode_u16(6, 4)
	bytes.encode_u32(44, payload.size())
	bytes.append_array(payload)
	return bytes


func same_time(copies: Array, player: Node) -> bool:
	for copy in copies:
		var time: float = copy.get_effect_time()
		if not copy.is_playing() or time <= 0.0 or not is_equal_approx(time, player.get_effect_time()):
			return false
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
