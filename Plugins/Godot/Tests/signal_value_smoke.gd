extends SceneTree

# #196 signals that carry a value (docs/design/signal-values.md): SignalValueGameIo.lfxp of
# CommentImageSmokeTests --game-io (GameIoCompilationTests.VerifySignalValues).
#   - two "hit" firings in one frame at Godot positions spawn two instances that each keep their own value
#     (read back through the instance signal "report" -> "where"; Godot (x, y, z) is effect (x, y, -z));
#   - "ping" -> "pong" carries each firing's number, in order;
#   - an Instance Input Signal "kick" -> "kicked" answers with its own instance's value;
#   - a valued signal fired without its value, or a plain one with a value, is refused (11, InvalidValueType);
#   - #263: firings past the per-frame limit are dropped and counted, and the live preview's "statistics"
#     message (liberafx_test_preview_link.gd statistics_message) carries the count and the limit. The platform
#     profile sets the limit to 100, under the 128 output events a frame that "ping" -> "pong" fills first.
var failures := 0
var events: Array[RefCounted] = []


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	player.signal_received.connect(func(event: RefCounted) -> void: events.append(event))
	var profile := FileAccess.open("user://signal_value_smoke.lfxprofile", FileAccess.WRITE)
	profile.store_string("[limits]\nsignalValuesPerFrame = 100\n")
	profile.close()
	player.runtime_profile = "user://signal_value_smoke.lfxprofile"
	var bytes := FileAccess.get_file_as_bytes("res://SignalValueGameIo.lfxp")
	if bytes.is_empty() or player._play_package(bytes) != 0 or not player.is_playing():
		push_error("FAIL: SignalValueGameIo.lfxp does not play")
		quit(1)
		return
	player.set_process_internal(false)
	var container := uuid(FileAccess.get_file_as_bytes("res://SignalValueGameIo.container"))
	check(player._advance(1.0 / 60.0) == 0, "first advance")

	check(player.send_signal_spatial("hit", 0, PackedFloat64Array([1, 2, 3])) == 0, "first hit at a Godot position")
	check(player.send_signal_spatial("hit", 0, PackedFloat64Array([4, 5, 6])) == 0, "second hit in the same frame")
	check(player.send_signal("hit") == 11, "a valued signal needs its value")
	check(player.send_signal("plain", PackedFloat64Array([1.0])) == 11, "a plain signal takes no value")
	check(player.send_signal("hit", PackedFloat64Array([1.0, 2.0])) == 11, "the value needs its width")
	check(player.send_signal("ping", PackedFloat64Array([1.5])) == 0, "first ping")
	check(player.send_signal("ping", PackedFloat64Array([2.5])) == 0, "second ping")
	check(player._advance(1.0 / 60.0) == 0, "advance after the firings")
	var pongs := named("pong")
	check(pongs.size() == 2 and values_of(pongs[0]) == PackedFloat64Array([1.5])
		and values_of(pongs[1]) == PackedFloat64Array([2.5]), "pong carries each firing's value in order")

	# The two spawned instances: find them by reporting from every candidate id.
	events.clear()
	var instances: Array[int] = []
	for instance_id in range(1, 65):
		if player.fire_instance_signal(container, instance_id, "report") == 0:
			instances.append(instance_id)
	check(player._advance(1.0 / 60.0) == 0, "advance after the reports")
	var where := named("where")
	check(instances.size() == 2 and where.size() == 2, "both instances report (%d, %d)" % [instances.size(), where.size()])
	if where.size() == 2:
		check(values_of(where[0]) == PackedFloat64Array([1, 2, -3])
			and values_of(where[1]) == PackedFloat64Array([4, 5, -6]),
			"each instance keeps its own firing's position, converted once")

	events.clear()
	if instances.size() == 2:
		check(player.fire_instance_signal_value(container, instances[0], "kick", PackedFloat64Array([7.0])) == 0
			and player.fire_instance_signal_value(container, instances[1], "kick", PackedFloat64Array([8.0])) == 0,
			"instance signals with a value")
		check(player.fire_instance_signal(container, instances[0], "kick") == 11, "a valued instance signal needs its value")
		check(player._advance(1.0 / 60.0) == 0, "advance after the kicks")
		var kicked := named("kicked")
		check(kicked.size() == 2 and values_of(kicked[0]) == PackedFloat64Array([7.0])
			and values_of(kicked[1]) == PackedFloat64Array([8.0])
			and kicked[0].instance_id == str(instances[0]) and kicked[1].instance_id == str(instances[1]),
			"each instance answers with its own value")
	const Link := preload("res://liberafx_test_preview_link.gd")
	var before := Link.statistics_message(player, 7)
	check(before.begins_with('{"type":"statistics","programSequence":7,"counters":{') and not before.contains("signalValueRejects")
		and before.contains(',"limits":{"signalValuesPerFrame":100},"effects":[{"signals":['), "statistics before any drop: " + before)
	check(before.count('"count":2}') == 3 and before.count('"count":') == 3, "#352: pong, where and kicked were sent twice each: " + before)
	check(player._advance(1.0 / 60.0) == 0, "advance before the burst")
	var rejected := 0
	for index in range(1000):
		if player.send_signal("ping", PackedFloat64Array([1.0])) != 0:
			rejected += 1
	var statistics := Link.statistics_message(player, 7)
	check(rejected == 1000 - 100 and (statistics.contains('"signalValueRejects":%d,' % rejected)
		or statistics.contains('"signalValueRejects":%d}' % rejected)), "statistics count the %d dropped firings: %s" % [rejected, statistics])
	# #290: a handler forces the other instance; what that one has sent and not yet delivered goes with it.
	if instances.size() == 2:
		check(player._advance(1.0 / 60.0) == 0, "advance after the burst")
		events.clear()
		player.signal_received.connect(func(event: RefCounted) -> void:
			if event.name == "where" and event.instance_id == str(instances[0]):
				check(player.force_terminate_child(container, instances[1]) == 0, "a handler forces the other instance"))
		check(player.fire_instance_signal(container, instances[0], "report") == 0
			and player.fire_instance_signal(container, instances[1], "report") == 0
			and player.send_signal("ping", PackedFloat64Array([3.0])) == 0, "both report again")
		check(player._advance(1.0 / 60.0) == 0, "advance after the last reports")
		var left := named("where")
		check(left.size() == 1 and left[0].instance_id == str(instances[0]) and named("pong").size() == 1,
			"the forced instance's report is dropped, the others arrive: %d, %d" % [left.size(), named("pong").size()])
	player.stop()
	# #581: an effect that divides by 0 after half a second plays on, and the message names the node.
	var link := Link.start(player)
	var wrong := FileAccess.get_file_as_string("res://PreviewWrongValue.node")
	link.feed([Link.frame(1, 6, 0, 0.1, FileAccess.get_file_as_bytes("res://PreviewWrongValue.lfxp"))])
	check(link.problems.is_empty() and link.statistics().is_empty(), "an effect without a wrong value and Signals has no report: %s %s" % [link.problems, link.statistics()])
	link.feed([Link.frame(2, 7, 6, 1.0)], 1.1)
	check(link.problems.is_empty() and player.is_playing() and link.statistics().contains('"effects":[{"values":[{"note":"Divide","nodes":["%s"' % wrong),
			"the message names %s: %s %s" % [wrong, link.problems, link.statistics()])

	# #445: an effect that stops after half a second (a broken program): the message names the node.
	wrong = FileAccess.get_file_as_string("res://PreviewFailure.node")
	check(link.feed([Link.frame(1, 8, 0, 0.1, FileAccess.get_file_as_bytes("res://PreviewFailure.lfxp"))]) and link.statistics().is_empty(),
			"PreviewFailure.lfxp plays, and an effect without an error and Signals has no report: %s %s" % [link.problems, link.statistics()])
	link.feed([Link.frame(2, 9, 8, 1.0)])
	for index in 60:
		if not link.problems.is_empty():
			break
		link.feed([])
	check(link.problems.size() == 1 and link.problems[0].contains("result 1") and link.get_state() == Link.State.CONNECTED
			and link.statistics().contains('"effects":[{"failure":{"result":1,"nodes":["%s"' % wrong),
			"the error names %s: %s %s" % [wrong, link.problems, link.statistics()])
	link.feed([])
	check(link.problems.is_empty() and link.sent.is_empty(), "and is said once: %s %s" % [link.problems, link.sent])
	check(link.feed([Link.frame(1, 10, 0, 0.0, bytes)], 1.1) and link.statistics().contains('"programSequence":10')
			and not link.statistics().contains('"failure"'), "the next program does not repeat it: %s" % [link.sent])
	# An effect that fails in its first step is refused; the preview keeps its player, and the next program plays.
	link.feed([Link.frame(1, 11, 0, 0.0, FileAccess.get_file_as_bytes("res://PreviewFailureAtStart.lfxp"))], 1.1)
	check(link.problems.size() == 1 and link.problems[0].contains("result 1"), "the failing start is told: %s" % [link.problems])
	link.feed([])
	check(link.problems.is_empty(), "the failing start is said once: %s" % [link.problems])
	check(link.feed([Link.frame(1, 12, 0, 0.0, bytes)], 1.1) and player.is_playing(), "the program after it plays: %s" % [link.problems])
	link.disconnect_preview()
	link.queue_free()
	player.queue_free()
	if failures == 0:
		print("PASS: signal values")
	quit(0 if failures == 0 else 1)


func named(port: String) -> Array[RefCounted]:
	var result: Array[RefCounted] = []
	for event in events:
		if event.name == port and event.kind_name == "output_signal":
			result.append(event)
	return result


func values_of(event: RefCounted) -> PackedFloat64Array:
	return event.values


func uuid(bytes: PackedByteArray) -> String:
	var hex := bytes.hex_encode()
	return "%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)]


func check(condition: bool, message: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
