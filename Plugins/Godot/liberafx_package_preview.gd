extends RefCounted
## Protocol-3 package receiver. The supplied player is exclusively reserved for preview.

const ResourceAdapter := preload("liberafx_resource_adapter.gd")
const HEADER_BYTES := 48
const MAX_SIGNAL_BYTES := 65536
const MAX_SIGNAL_REQUESTS := 32
const STEP := 1.0 / 60.0
const STEPS_PER_FRAME := 60
const MAX_CATCHUP_MS := 8.0
const IDENTITY := [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]

var _player: Node
var _generation: int = -1
var _sequence: int = -1
var _signal_sequence: int = -1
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
	_sequence = -1
	_signal_sequence = -1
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


func _is_uuid(text: String) -> bool:
	if text.length() != 36:
		return false
	for index in range(text.length()):
		var character := text.substr(index, 1).to_lower()
		if index in [8, 13, 18, 23]:
			if character != "-":
				return false
		elif character not in "0123456789abcdef":
			return false
	return true


func _parse_nonnegative_i64(text: String) -> int:
	if text.is_empty() or text.length() > 19 or (text.length() > 1 and text.begins_with("0")):
		return -1
	for index in range(text.length()):
		if text.substr(index, 1) not in "0123456789":
			return -1
	if text.length() == 19 and text > "9223372036854775807":
		return -1
	return text.to_int()


## #263: the "statistics" message for the editor: the nonzero counters of the previewed effect (summed over the
## player and its copies, cumulative) and the per-frame limit of valued signal firings; "" when nothing plays.
## {"type":"statistics","programSequence":N,"counters":{id:u64},"limits":{"signalValuesPerFrame":u32}}
## #376: with "groups":[{"id":uuid,"name":text,"rejected":u64,"limit":u64,"memory":bool}] while a Spawnable Group has
## left new instances out.
## #413: with "boxes":[{"node":uuid,"renderer":text,"camera":bool,"min":[x,y,z],"max":[x,y,z],"nearMin":[x,y,z],"nearMax":[x,y,z]}],
## at most 64, once GPU sprites, models or ribbons were drawn: where, in metres in the space of the renderer's Bounds, since this
## program came (LiberaFxEffect._get_draw_boxes). A copy of the player has entries of its own.
## #445, #352: with "effects":[report], one for the player and each copy, once one stopped with an error or sent an Output Signal
## (LiberaFxEffect._get_preview_report).
func statistics_message(program_sequence: int) -> String:
	var counters := {}
	var limit := 0
	var groups := {}
	var read := false
	var players: Array[Node] = [_player]
	players.append_array(_copies)
	for player in players:
		if not is_instance_valid(player):
			continue
		var statistics: Dictionary = player.call("get_statistics")
		if statistics.is_empty():
			continue
		read = true
		limit = maxi(limit, int(statistics.get("signal_values_per_frame", 0)))
		var effect_counters: Dictionary = statistics.get("counters", {})
		for id in effect_counters:
			counters[id] = int(counters.get(id, 0)) + int(effect_counters[id]["value"])
		for group: Dictionary in statistics.get("group_limits", []):
			var key := "%s %s" % [group["id"], group["memory"]]
			if groups.has(key):
				groups[key]["rejected"] += group["rejected"]
			elif groups.size() < 32:
				groups[key] = group
	var boxes := _boxes(players)
	var effects := _reports(players)
	if not read and boxes.is_empty() and effects.is_empty():
		return ""
	var ids := counters.keys()
	ids.sort()
	var parts := PackedStringArray()
	for id in ids:
		if int(counters[id]) != 0:
			parts.append("\"%s\":%d" % [id, int(counters[id])])
	var group_parts := PackedStringArray()
	for group: Dictionary in groups.values():
		group_parts.append("{\"id\":\"%s\",\"name\":%s,\"rejected\":%d,\"limit\":%d,\"memory\":%s}" % [
				group["id"], JSON.stringify(group["name"]), group["rejected"], group["limit"], str(group["memory"])])
	return "{\"type\":\"statistics\",\"programSequence\":%d,\"counters\":{%s},\"limits\":{\"signalValuesPerFrame\":%d}%s}" % [
			program_sequence, ",".join(parts), limit,
			("" if group_parts.is_empty() else ",\"groups\":[%s]" % ",".join(group_parts)) +
			("" if boxes.is_empty() else ",\"boxes\":%s" % JSON.stringify(boxes)) +
			("" if effects.is_empty() else ",\"effects\":[%s]" % ",".join(effects))]


func _reports(players: Array[Node]) -> PackedStringArray:
	var out := PackedStringArray()
	for player in players:
		if not is_instance_valid(player) or not player.has_method("_get_preview_report") or out.size() == 64:
			continue
		var report := str(player.call("_get_preview_report"))
		if not report.is_empty() and report != '{"signals":[]}':
			out.append(report)
	return out


# Measuring starts from nothing with every program, and goes on over its replays.
func _measure(player: Node, measure: bool) -> void:
	if is_instance_valid(player) and player.has_method("_set_measure_draw_boxes"):
		player.call("_set_measure_draw_boxes", measure)


func _boxes(players: Array[Node]) -> Array:
	var out := []
	for player in players:
		if not is_instance_valid(player) or not player.has_method("_get_draw_boxes"):
			continue
		for box: Dictionary in player.call("_get_draw_boxes"):
			if out.size() == 64:
				return out
			var item := {"node": box["node"], "renderer": box["renderer"], "camera": box["camera"]}
			for corner: Array in [["min", "min"], ["max", "max"], ["nearMin", "near_min"], ["nearMax", "near_max"]]:
				# Tenths of a millimetre: a message is sent when something changed.
				item[corner[0]] = Array(box[corner[1]]).map(func(value: float) -> float: return snappedf(value, 0.0001))
			out.append(item)
	return out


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


func _fail(message: String, result: int = ERR_INVALID_DATA) -> Dictionary:
	error = message
	return {"result": result, "resync": false}


func consume(bytes: PackedByteArray) -> Dictionary:
	if bytes.size() < HEADER_BYTES or bytes.slice(0, 4).get_string_from_ascii() != "LFXP" \
			or bytes.decode_u16(4) != 1:
		return _fail("Invalid preview frame.")
	var kind := bytes.decode_u16(6)
	var sequence := bytes.decode_u64(8)
	var base := bytes.decode_u64(16)
	var time := bytes.decode_double(24)
	var rate := bytes.decode_double(32)
	var flags := bytes.decode_u32(40)
	var length := bytes.decode_u32(44)
	if kind < 1 or kind > 5 or sequence < 0 or base < 0 or length != bytes.size() - HEADER_BYTES \
			or not is_finite(time) or time < 0 \
			or not is_finite(rate) or rate < 0 or (flags & ~3) != 0:
		return _fail("Invalid or unsupported preview frame.")
	if (kind == 1 and (base != 0 or length == 0)) \
			or (kind == 2 and length != 0) \
			or (kind == 3 and (base != 0 or length > 4096)) \
			or (kind == 4 and (sequence != 0 or base != 0 or time != 0.0 or rate != 0.0 \
					or flags != 0 or length == 0 or length > MAX_SIGNAL_BYTES)):
		return _fail("Invalid preview frame payload.")
	if kind == 4:
		var control: Variant = JSON.parse_string(bytes.slice(HEADER_BYTES).get_string_from_utf8())
		if control is Dictionary and control.get("type") == "preview_motion" and control.size() == 2:
			var lanes: Variant = control.get("matrices")
			if not lanes is Array or lanes.is_empty() or lanes.size() % 16 != 0 or lanes.size() > 16 * 64:
				return _fail("Invalid preview motion matrices.")
			for lane in lanes:
				if not (lane is float or lane is int) or not is_finite(float(lane)) or abs(float(lane)) > 1000.0:
					return _fail("Invalid preview motion matrices.")
			var matrices: Array = []
			for start in range(0, lanes.size(), 16):
				var matrix: Array = []
				for lane in range(16):
					matrix.append(float(lanes[start + lane]))
				if matrix[12] != 0.0 or matrix[13] != 0.0 or matrix[14] != 0.0 or matrix[15] != 1.0:
					return _fail("Invalid preview motion matrices.")
				matrices.append(matrix)
			var recreate := matrices.size() != _matrices.size()
			_matrices = matrices
			if _has_program and _owns_player():
				var result := _build_copies(ResourceAdapter.resolve_package_resources(_package)) if recreate \
						else _place_instances()
				if result != 0:
					return _fail("Cannot move the preview effect.", result)
			return {"result": 0, "resync": false}
		if control is Dictionary and control.get("type") == "preview_quality" and control.size() == 2:
			# #109 editor tier preview: -1 returns to the game's quality_tier_override.
			var tier: Variant = control.get("tier")
			if not (tier is float or tier is int) or float(tier) != floor(float(tier)) or int(tier) < -1 or int(tier) > 4:
				return _fail("Invalid preview quality tier.")
			# The editor sends the tier before a program, so the first spawns already see it.
			_quality_tier = int(tier)
			if _owns_player():
				_apply_quality()
			return {"result": 0, "resync": false}
		if control is Dictionary and control.get("type") == "preview_lod_distance" and control.size() == 2:
			# #146/#185 editor LOD preview: a fixed camera distance in metres for every camera, -1 = Auto.
			var distance: Variant = control.get("distance")
			if not (distance is float or distance is int) or is_nan(float(distance)) or is_inf(float(distance)) \
					or (float(distance) < 0.0 and float(distance) != -1.0):
				return _fail("Invalid preview LOD distance.")
			_lod_distance = float(distance)
			if _saved_lod_distance == null:
				_saved_lod_distance = float(ClassDB.class_call_static("LiberaFxQuality", "get_lod_distance"))
			ClassDB.class_call_static("LiberaFxQuality", "set_lod_distance",
					_lod_distance if _lod_distance >= 0.0 else float(_saved_lod_distance))
			return {"result": 0, "resync": false}
		if control is Dictionary and control.get("type") == "preview_reset" and control.size() == 1:
			_free_copies()
			_matrices = [IDENTITY]
			if _owns_player():
				_player.call("stop")
			_package = PackedByteArray()
			_generation = -1
			_sequence = -1
			_signal_sequence = -1
			_has_program = false
			_time = 0.0
			_target = 0.0
			_frame_targets.clear()
			_finished = false
			_seeking = false
			return {"result": 0, "resync": false, "reset": true}
		return _consume_signals(bytes.slice(HEADER_BYTES))
	if kind == 5:
		if sequence <= 0 or sequence <= _sequence or not _has_program or not _owns_player():
			return {"result": 0, "resync": sequence > 0 and sequence <= _sequence}
		var delta: Variant = JSON.parse_string(bytes.slice(HEADER_BYTES).get_string_from_utf8())
		if not delta is Dictionary or delta.get("type") != "parameter_delta" \
				or typeof(delta.get("sequence")) != TYPE_INT or int(delta["sequence"]) != sequence:
			return _fail("Parameter delta sequence does not match its preview frame.")
		if int(_player.call("_apply_parameter_delta", bytes.slice(HEADER_BYTES))) != 0:
			return {"result": 0, "resync": true}
		for copy in _copies:
			if int(copy.call("_apply_parameter_delta", bytes.slice(HEADER_BYTES))) != 0:
				return {"result": 0, "resync": true}
		for player: Node in [_player] + _copies:
			_measure(player, true) # another value: what was drawn before no longer counts
		# The dedicated preview player is paused between explicit editor ticks.
		# Re-evaluate the current time and refresh render adapters without advancing.
		if _advance(0.0) != 0:
			return _fail("Godot could not refresh the paused parameter delta.", FAILED)
		_sequence = sequence
		return {"result": 0, "resync": false, "sequence": sequence}
	if sequence < _sequence:
		return {"result": 0, "resync": false}
	if kind == 2 and (not _has_program or base != _sequence or sequence == _sequence):
		return {"result": 0, "resync": true}
	if kind == 3:
		error = bytes.slice(HEADER_BYTES).get_string_from_utf8()
		_sequence = sequence
		return {"result": 0, "resync": false, "diagnostic": error}
	if kind == 1:
		var package := bytes.slice(HEADER_BYTES)
		if package.size() < 24 or package.slice(0, 4).get_string_from_ascii() != "LFXP":
			return _fail("Expected a compiled .lfxp package (LFXP signature).")
		if _generation >= 0 and not _owns_player():
			return _fail("Preview player was replaced externally.", ERR_BUSY)
		if _generation < 0 and _player.call("is_playing"):
			return _fail("Preview player is no longer idle.", ERR_BUSY)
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
			return _fail("Godot rejected the preview package (result %d): %s" % [
					result, str(_player.call("get_gpu_error"))], result)
		_generation = int(_player.call("get_playback_generation"))
		_player.set_process_internal(false)
		_package = package
		_time = 0.0
		_frame_targets.clear()
		_finished = false
		_signal_sequence = -1
		result = _build_copies(resources)
		if result != 0:
			return _fail("Initial package evaluation failed (result %d)." % result, result)
		_has_program = true
	_set_target(time)
	_sequence = sequence
	error = ""
	return {"result": 0, "resync": false, "snapshot": kind == 1, "sequence": sequence}


func _consume_signals(payload: PackedByteArray) -> Dictionary:
	if not _has_program or not _owns_player():
		return _fail("Editor Send arrived without an owned preview package.", ERR_BUSY)
	var parsed: Variant = JSON.parse_string(payload.get_string_from_utf8())
	if not parsed is Dictionary or parsed.size() != 5 \
			or parsed.get("type") != "godot_preview_signals" \
			or typeof(parsed.get("sequence")) != TYPE_STRING \
			or typeof(parsed.get("timeSeconds")) not in [TYPE_INT, TYPE_FLOAT] \
			or typeof(parsed.get("baseSequence")) != TYPE_STRING \
			or not parsed.get("requests") is Array \
			or parsed["requests"].is_empty() or parsed["requests"].size() > MAX_SIGNAL_REQUESTS:
		return _fail("Invalid Editor Send request payload.")
	var sequence := _parse_nonnegative_i64(parsed["sequence"])
	var time: float = float(parsed["timeSeconds"])
	var base := _parse_nonnegative_i64(parsed["baseSequence"])
	if sequence < 0 or base < 0 or base > 9223372036854775807 - MAX_SIGNAL_REQUESTS:
		return _fail("Invalid Editor Send request sequence.")
	if sequence <= _sequence:
		return {"result": 0, "resync": false}
	if not is_finite(time) or time < 0:
		return _fail("Invalid Editor Send request sequence.")
	if _signal_sequence >= 0 and base != _signal_sequence:
		return {"result": 0, "resync": true}
	var requests: Array = parsed["requests"]
	var expected := base
	for request in requests:
		if not request is Dictionary or typeof(request.get("sequence")) != TYPE_STRING \
				or not request.has("nodeId") or typeof(request["nodeId"]) != TYPE_STRING \
				or not _is_uuid(request["nodeId"]):
			return _fail("Invalid Editor Send request entry.")
		expected += 1
		if _parse_nonnegative_i64(request["sequence"]) != expected:
			return _fail("Editor Send request sequence is not contiguous.")
	for request in requests:
		var result: int = _player.call("_dispatch_signal", request["nodeId"])
		if result != 0:
			return _fail("Godot rejected Editor Send signal %s (result %d)." % [
					request["nodeId"], result], result)
		for copy in _copies:
			copy.call("_dispatch_signal", request["nodeId"])
	var advance_result: int = _advance(0.0)
	if advance_result != 0:
		return _fail("Godot failed to evaluate an Editor Send signal (result %d)." % advance_result,
				advance_result)
	_signal_sequence = expected
	_set_target(time)
	# Control frames stand outside the frame sequence: the next Playback still builds on the last frame.
	error = ""
	return {"result": 0, "resync": false, "signals": requests, "sequence": sequence}


func tick() -> int:
	if not _has_program:
		return 0
	if not _owns_player():
		error = "Preview player was replaced externally."
		return ERR_BUSY
	if _target + 0.000000001 < _time:
		var result: int = _player.call("_play_package", _package)
		if result != 0:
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
	if result == 0 and not _player.call("is_playing"):
		# Natural completion increments the native generation.
		_generation = int(_player.call("get_playback_generation"))
		_finished = true
	return result
