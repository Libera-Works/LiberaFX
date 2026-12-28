extends RefCounted
## What the live preview shows (#574): one player, reserved for it, and its copies. What the editor sends comes in through
## liberafx_live_preview.gd, checked and in order by Core's live preview library.

const ResourceAdapter := preload("liberafx_resource_adapter.gd")
const STEP := 1.0 / 60.0
const STEPS_PER_FRAME := 60
const MAX_CATCHUP_MS := 8.0
const IDENTITY := [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]

var _player: Node
var _generation: int = -1
var _has_program := false
var _package := PackedByteArray()
var _time := 0.0
var _target := 0.0
# #250: the times of the preview states not yet reached, oldest first. Each state ends its own advance, so two states
# that arrive in one engine frame (Game FPS above the editor's rate) play as two frames, not one merged advance.
var _frame_targets: Array[float] = []
const MAX_FRAME_TARGETS := 64
var _finished := false
var _seeking := false
# #109 editor tier preview: the editor's tier (-1: none) and the player's own quality_tier_override before the preview set it.
var _quality_tier := -1
var _saved_quality: Variant = null
# #146/#185 editor LOD preview: the distance it set (-1: none) and the game's LiberaFxQuality LOD distance before it.
var _lod_distance := -1.0
var _saved_lod_distance: Variant = null
# #179 preview motion: one owner matrix per instance (16 numbers, row-major, column vectors, effect space, metres).
# Instance 0 is the reserved player; Random scatter adds copies of it (same package, same play frame) next to it.
var _matrices: Array = [IDENTITY]
var _copies: Array[Node] = []
var error := ""



func is_seeking() -> bool:
	return _seeking


func initialize(player: Node) -> void:
	_player = player


func close() -> void:
	_free_copies()
	_matrices = [IDENTITY]
	_measure(_player, false)
	if _owns_player() and _player.call("is_playing"):
		_player.call("stop")
	# The preview's tier leaves with it: the player gets its own quality_tier_override back.
	if _saved_quality != null and is_instance_valid(_player):
		_player.set("quality_tier_override", int(_saved_quality))
	_saved_quality = null
	_quality_tier = -1
	# The preview's LOD distance leaves with it too.
	if _saved_lod_distance != null:
		ClassDB.class_call_static("LiberaFxQuality", "set_lod_distance", float(_saved_lod_distance))
	_saved_lod_distance = null
	_lod_distance = -1.0
	_player = null
	_package = PackedByteArray()
	_generation = -1
	_has_program = false
	_time = 0.0
	_target = 0.0
	_frame_targets.clear()
	_finished = false
	_seeking = false


## The package on show (empty before the first one).
func get_package() -> PackedByteArray:
	return _package


## #354: gives another player what the previewed one plays with, except its place and motion.
func prepare_player(player: Node) -> void:
	player.call("copy_bindings_from", _player)
	if _quality_tier >= 0:
		player.set("quality_tier_override", _quality_tier)


func _owns_player() -> bool:
	return is_instance_valid(_player) and _generation >= 0 \
			and int(_player.call("get_playback_generation")) == _generation


## What the player and its copies report, for the editor (LiberaPreviewConnection reads it): their counters and Spawnable Group
## limits (#263, #376), where their GPU renderers drew (#413) and their preview reports (#445, #352).
func statistics() -> Dictionary:
	var counters := []
	var groups := []
	var boxes := []
	var reports := PackedStringArray()
	var limit := 0
	for player: Node in [_player] + _copies:
		if not is_instance_valid(player):
			continue
		boxes.append_array(player.call("_get_draw_boxes"))
		reports.append(str(player.call("_get_preview_report")))
		var read: Dictionary = player.call("get_statistics")
		if not read.is_empty():
			counters.append(read["counters"])
			groups.append_array(read["group_limits"])
			limit = maxi(limit, int(read["signal_values_per_frame"]))
	return {"playing": not counters.is_empty(), "signal_values_per_frame": limit, "counters": counters, "groups": groups,
			"boxes": boxes, "reports": reports}


# Measuring starts from nothing with every program, and goes on over its replays.
func _measure(player: Node, measure: bool) -> void:
	if is_instance_valid(player) and player.has_method("_set_measure_draw_boxes"):
		player.call("_set_measure_draw_boxes", measure)


## The preview copies (Random scatter), in instance order 1..N-1.
func get_copies() -> Array[Node]:
	return _copies


func _free_copies() -> void:
	for copy in _copies:
		if is_instance_valid(copy):
			if copy.call("is_playing"):
				copy.call("stop")
			copy.queue_free()
	_copies.clear()


# One copy of the reserved player per extra instance. Every instance starts the package together: when the preview
# is already past 0 the reserved player starts again too, and tick() catches them all up to the preview time in the
# same shared world frames, so they meet in World Fields from their first frame like game instances.
func _build_copies(resources: Dictionary) -> int:
	_free_copies()
	if _time > 0.000000001:
		var restarted: int = _player.call("_play_package", _package)
		if restarted != 0:
			return restarted
		_generation = int(_player.call("get_playback_generation"))
		_player.set_process_internal(false)
		_time = 0.0
		_finished = false
	# Every way to start over comes through here. The tree's shared world stays, so the wind that the last run left in
	# it goes now, as in Unity and Unreal, whose previews start with a fresh world (#187).
	var cleared: int = _player.call("_clear_lingering_wind")
	if cleared != 0:
		return cleared
	var parent := _player.get_parent()
	for index in range(1, _matrices.size()):
		# A fresh player with the previewed player's settings and bindings (duplicate() would copy its render nodes).
		var copy: Node = ClassDB.instantiate(_player.get_class())
		for property in _player.get_property_list():
			if property["usage"] & PROPERTY_USAGE_STORAGE and property["name"] != "name" and property["name"] != "script":
				copy.set(property["name"], _player.get(property["name"]))
		copy.call("copy_bindings_from", _player)
		copy.name = "%s_preview_%d" % [_player.name, index]
		parent.add_child(copy)
		copy.set_process_internal(false)
		if not resources.is_empty():
			ResourceAdapter.bind_resources(copy, resources)
		if _quality_tier >= 0:
			copy.set("quality_tier_override", _quality_tier)
		_measure(copy, true)
		var result: int = copy.call("_play_package", _package)
		if result != 0:
			return result
		_copies.append(copy)
	# Placed before the first frame: each instance's origin is its owner's place when it starts.
	var placed := _place_instances()
	if placed != 0:
		return placed
	return _advance(0.0)


func _place_instances() -> int:
	var players: Array[Node] = [_player]
	players.append_array(_copies)
	for index in range(players.size()):
		if index > 0 or _owns_player():
			var result: int = players[index].call("set_preview_transform",
					PackedFloat64Array(_matrices[mini(index, _matrices.size() - 1)]))
			if result != 0:
				return result
	return 0


# Applies the editor's tier to the reserved player (-1 gives the player its own quality_tier_override back).
func _apply_quality() -> void:
	for copy in _copies:
		if is_instance_valid(copy) and _quality_tier >= 0:
			copy.set("quality_tier_override", _quality_tier)
	if not is_instance_valid(_player):
		return
	if _quality_tier >= 0:
		if _saved_quality == null:
			_saved_quality = int(_player.get("quality_tier_override"))
		_player.set("quality_tier_override", _quality_tier)
	elif _saved_quality != null:
		_player.set("quality_tier_override", int(_saved_quality))
		_saved_quality = null


## Replaces the effect and plays it to this time. "" when it did, else why it cannot.
func accept_package(package: PackedByteArray, time: float) -> String:
	error = _play(package)
	if error.is_empty():
		_set_target(time)
	return error


func _play(package: PackedByteArray) -> String:
	if package.size() < 24 or package.slice(0, 4).get_string_from_ascii() != "LFXP":
		return "Expected a compiled .lfxp package (LFXP signature)."
	if _generation >= 0 and not _owns_player():
		return "Preview player was replaced externally."
	if _generation < 0 and _player.call("is_playing"):
		return "Preview player is no longer idle."
	# The package's res:// meshes, textures and materials: bindings change only on an idle player.
	var resources := ResourceAdapter.resolve_package_resources(package)
	if not resources.is_empty():
		if _player.call("is_playing"):
			_player.call("stop")
		ResourceAdapter.bind_resources(_player, resources)
	_apply_quality()
	_measure(_player, true)
	var result: int = _player.call("_play_package", package)
	if result != 0:
		_follow_end()
		return "Godot rejected the preview package (result %d): %s" % [result, str(_player.call("get_gpu_error"))]
	_generation = int(_player.call("get_playback_generation"))
	_player.set_process_internal(false)
	_package = package
	_time = 0.0
	_frame_targets.clear()
	_finished = false
	result = _build_copies(resources)
	if result != 0:
		return "Initial package evaluation failed (result %d)." % result
	_has_program = true
	return ""


func set_time(time: float) -> void:
	error = ""
	_set_target(time)


## False when the whole package has to come instead.
func apply_parameters(json: PackedByteArray) -> bool:
	if not _has_program or not _owns_player():
		return false
	var players: Array[Node] = [_player]
	players.append_array(_copies)
	for player in players:
		if int(player.call("_apply_parameter_delta", json)) != 0:
			return false
	for player in players:
		_measure(player, true) # another value: what was drawn before no longer counts
	# The player stands still between ticks: evaluated again at the time it is at.
	return _advance(0.0) == 0


## One matrix of 16 numbers for each instance to show. "" when it did, else why it cannot.
func set_instances(lanes: PackedFloat64Array) -> String:
	var matrices: Array = []
	for start in range(0, lanes.size(), 16):
		matrices.append(Array(lanes.slice(start, start + 16)))
	var recreate := matrices.size() != _matrices.size()
	_matrices = matrices
	if _has_program and _owns_player():
		var result := _build_copies(ResourceAdapter.resolve_package_resources(_package)) if recreate \
				else _place_instances()
		if result != 0:
			return "Cannot move the preview effect."
	return ""


## #109: -1 returns to the game's quality_tier_override. It comes before a program, so the first spawns already see it.
func set_quality(tier: int) -> void:
	_quality_tier = tier
	if _owns_player():
		_apply_quality()


## #146/#185: a fixed camera distance in metres for every camera, -1 = Auto.
func set_lod_distance(distance: float) -> void:
	_lod_distance = distance
	if _saved_lod_distance == null:
		_saved_lod_distance = float(ClassDB.class_call_static("LiberaFxQuality", "get_lod_distance"))
	ClassDB.class_call_static("LiberaFxQuality", "set_lod_distance",
			_lod_distance if _lod_distance >= 0.0 else float(_saved_lod_distance))


## Editor Send: fires these Signal nodes in every instance. "" when it did, else why it cannot. time: -1 when the editor names none.
func send_signals(nodes: PackedStringArray, time: float) -> String:
	if not _has_program or not _owns_player():
		return "Editor Send arrived without an owned preview package."
	for node in nodes:
		var result: int = _player.call("_dispatch_signal", node)
		if result != 0:
			return "Godot rejected Editor Send signal %s (result %d)." % [node, result]
		for copy in _copies:
			copy.call("_dispatch_signal", node)
	var advanced := _advance(0.0)
	if advanced != 0:
		return "Godot failed to evaluate an Editor Send signal (result %d)." % advanced
	if time >= 0.0:
		_set_target(time)
	error = ""
	return ""


## The author opened another effect: nothing is shown until its package comes.
func reset() -> void:
	_free_copies()
	_matrices = [IDENTITY]
	if _owns_player():
		_player.call("stop")
	_package = PackedByteArray()
	_generation = -1
	_has_program = false
	_time = 0.0
	_target = 0.0
	_frame_targets.clear()
	_finished = false
	_seeking = false


func tick() -> int:
	if not _has_program:
		return 0
	if not _owns_player():
		error = "Preview player was replaced externally."
		return ERR_BUSY
	if _target + 0.000000001 < _time:
		var result: int = _player.call("_play_package", _package)
		if result != 0:
			_follow_end()
			error = "Could not restart preview package (result %d)." % result
			return result
		_generation = int(_player.call("get_playback_generation"))
		_player.set_process_internal(false)
		_time = 0.0
		_finished = false
		result = _build_copies(ResourceAdapter.resolve_package_resources(_package))
		if result != 0:
			error = "Could not restart the preview instances (result %d)." % result
			return result
	var start_usec := Time.get_ticks_usec()
	for step_index in range(STEPS_PER_FRAME):
		# #250: the next preview state not yet reached ends this advance (steps of at most STEP up to it).
		while not _frame_targets.is_empty() and _frame_targets[0] <= _time + 0.000000001:
			_frame_targets.pop_front()
		var goal := _target if _frame_targets.is_empty() else minf(_frame_targets[0], _target)
		if _finished or _time + 0.000000001 >= goal:
			break
		if step_index > 0 and (Time.get_ticks_usec() - start_usec) >= MAX_CATCHUP_MS * 1000.0:
			break
		var delta: float = minf(STEP, goal - _time)
		var step_result := _advance(delta)
		if step_result != 0:
			_seeking = false
			error = "Package evaluation failed (result %d): %s" % [step_result, str(_player.call("get_gpu_error"))]
			return step_result
		_time += delta
	_seeking = not _finished and (_time + 0.000000001 < _target)
	return 0


# The time the preview plays to. A later time is queued as its own frame (#250); an earlier one (a seek back) drops
# the queue, and tick() restarts the package.
func _set_target(time: float) -> void:
	if time + 0.000000001 < _target:
		_frame_targets.clear()
	elif time > _target + 0.000000001:
		if _frame_targets.size() >= MAX_FRAME_TARGETS:
			_frame_targets.pop_front()
		_frame_targets.append(time)
	_target = time


# One preview step: the reserved player and every playing copy advance together in one frame of the tree's shared
# world (advance_together), as game players do, so they write and read World Fields together.
func _advance(delta: float) -> int:
	var playing: Array = []
	for copy in _copies:
		if is_instance_valid(copy) and copy.call("is_playing"):
			playing.append(copy)
	var result: int = _player.call("_advance_together", playing, delta)
	if result == 0 and _player.call("is_playing") and not _owns_player():
		error = "Preview player was replaced during evaluation."
		return ERR_BUSY
	_follow_end()
	return result


# An end increments the native generation, whether the effect is over or stopped with an error (#574). The player is still
# this preview's.
func _follow_end() -> void:
	if _generation >= 0 and not _player.call("is_playing"):
		_generation = int(_player.call("get_playback_generation"))
		_finished = true
