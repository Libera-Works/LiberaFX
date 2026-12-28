extends SceneTree

# #574 (docs/design/shared-plugin-code.md §2.4): plays playback-table.txt, the table of calls and what an effect does then, which every
# engine plays (Unreal Libera.Runtime.PlaybackTable, Unity LiberaPlaybackTableVerification). The grammar stands at the top of the table.
# A line that this player does not know is an error with its number. Frames are 1/60 s (--fixed-fps 60).

const PackageScript := preload("res://liberafx_package.gd")
const ENGINE := "godot"
const STATES := ["idle", "loading", "playing", "ending", "finished", "failed"]
const ENDS := ["ended", "stopped", "failed"]
const TYPES := ["gone", "hidden", "shown", "paused", "resumed"]
const REASONS := ["", ":ended", ":stopped", ":owner", ":failed", ":off"]

# Processes after the effects, which ask for their frame then, and before the frame of all of them, which is the last thing of _process.
class Late extends Node:
	var made := Callable()
	func _process(_delta: float) -> void:
		if made.is_valid():
			var now := made
			made = Callable()
			now.call()

var late := Late.new()
var failures := 0
var cases: Array[Dictionary] = []
var both: Array = [null, null] # the effect of the case and the one beside it
var ids := {} # effect id -> [0 or 1, number of the play]
var plays := [0, 0]
var closed := [0, 0] # plays that have told their end
var now := 0 # frames of the case
var heard: Array[String] = []
var handler: Array = [] # event, call; empty once it was made


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	if read_table(FileAccess.get_file_as_string("res://playback-table.txt")):
		Engine.get_singleton("LiberaFxGlobals").state_signal.connect(hear_state)
		late.process_priority = 1000
		root.add_child(late)
		await process_frame # so that the first case has whole frames too
		await process_frame
		var played := 0
		for item in cases:
			if item.absent:
				continue
			await play(item)
			played += 1
		if failures == 0:
			print("PASS: playback table, %d of %d cases" % [played, cases.size()])
	quit(1 if failures > 0 else 0)


func play(item: Dictionary) -> void:
	heard.clear()
	ids.clear()
	plays = [0, 0]
	closed = [0, 0]
	now = 0
	handler = item.handler.duplicate()
	for index in 2:
		both[index] = place(item.package, index)
	var report: Array[String] = []
	var wrong := false
	for index: int in item.steps.size():
		var step: Dictionary = item.steps[index]
		var parts: PackedStringArray = step.made.split(":")
		var refused := false
		if parts[0] == "frame":
			for frame in int(parts[1]):
				now += 1
				await process_frame
				remember()
		elif parts[0] == "late":
			now += 1
			var answer := [false]
			late.made = func() -> void: answer[0] = make(step.made.trim_prefix("late:"))
			await process_frame
			remember()
			refused = answer[0]
		else:
			refused = make(step.made)
			if not heard.is_empty():
				heard.append("/")
		var found := look()
		found["call"] = "refused" if refused else "ok"
		found["events"] = " ".join(heard)
		heard.clear()
		for field: String in found:
			var expected: String = item.differs.get("%d %s" % [index + 1, field], step[field])
			if expected != "-" and found[field] != expected:
				wrong = true
				report.append("playback-table.txt(%d) %s, %s: %s is '%s', not '%s'" % [step.line, item.name, step.made, field, found[field], expected])
		report.append("  found: do %s | %s time=%s cpu=%s%s | %s" % [step.made, found.state, found.time, found.cpu, " refused" if refused else "", found.events])
	if wrong:
		failures += 1
		push_error("FAIL: " + "\n".join(report))
	for effect: Variant in both:
		if is_instance_valid(effect):
			effect.free()
	await process_frame
	await process_frame


func state(index: int) -> String:
	var effect: Variant = both[index]
	if not is_instance_valid(effect):
		return "deleted"
	return STATES[effect.get_state()] + ("+paused" if effect.get_paused() else "")


func look() -> Dictionary:
	var effect: Variant = both[0]
	if not is_instance_valid(effect):
		return {"state": "deleted", "time": "0", "cpu": "0"}
	return {"state": state(0),
		"time": str(roundi(effect.get_effect_time() * 60)), "cpu": str(effect.get_statistics().get("cpu_particles", 0))}


# Returns whether the engine refused the call.
func make(text: String) -> bool:
	var second := text.begins_with("b.")
	var parts := text.trim_prefix("b.").split(":")
	var effect: Variant = both[1 if second else 0]
	if not is_instance_valid(effect):
		return true
	var result: Variant = 0
	match parts[0]:
		"start": result = effect.play()
		"stop": result = effect.stop(parts[1] if parts.size() > 1 else "")
		"finish": result = effect.finish()
		"restart": result = effect.restart()
		"pause": effect.set_paused(true)
		"resume": effect.set_paused(false)
		"signal": result = effect.send_signal("Go")
		"prewarm": result = effect.prewarm()
		"break": effect.call("_test_break_clock")
		"assign": effect.package = package(parts[1])
		"delete": effect.queue_free() # free() is refused in a handler of its own signal
	remember()
	return result != 0


func remember() -> void:
	for index in 2:
		var id: int = both[index].get_effect_id() if is_instance_valid(both[index]) else 0
		if id != 0 and not ids.has(id):
			plays[index] += 1
			ids[id] = [index, plays[index]]


func place(name: String, index: int) -> LiberaFxEffect:
	var effect := LiberaFxEffect.new()
	effect.autoplay = false
	if name != "none":
		effect.package = package(name)
	root.add_child(effect)
	effect.signal_received.connect(func(event: RefCounted) -> void: hear_signal(index, event))
	effect.failed.connect(func(_code: int, _message: String) -> void: hear(index, "error", "error", closed[index] + 1))
	effect.finished.connect(func(reason: int) -> void: hear_end(index, reason))
	return effect


func package(name: String) -> Resource:
	var made: Resource = PackageScript.new()
	made.package_bytes = FileAccess.get_file_as_bytes("res://playback-%s.lfxp" % name)
	return made


func hear_signal(index: int, event: RefCounted) -> void:
	remember()
	hear(index, "signal", "signal:" + event.name, ids.get(event.effect_id, [index, 0])[1])


# Neither the error nor the end carries the ID of its play: they belong to the oldest play that has not told its end.
func hear_end(index: int, reason: int) -> void:
	closed[index] += 1
	hear(index, "finished", "finished:" + ENDS[reason], closed[index])


func hear_state(effect_id: int, instance_number: int, type: int, reason: int) -> void:
	remember()
	if instance_number == 0 and ids.has(effect_id):
		hear(ids[effect_id][0], "", TYPES[type] + REASONS[reason], ids[effect_id][1])


func hear(index: int, event: String, text: String, number: int) -> void:
	var second := "b." if index == 1 else ""
	heard.append("%s%s#%d@%d(%s)" % [second, text, number, now, state(index)])
	if not handler.is_empty() and handler[0] == second + event:
		var call: String = handler[1]
		handler = []
		heard.append("call:refused" if make(call) else "call:ok")


func read_table(text: String) -> bool:
	var number := 0
	for raw in text.split("\n"):
		number += 1
		var line := raw.strip_edges()
		if line.is_empty() or line.begins_with("#"):
			continue
		if not read_line(line, number):
			failures += 1
			push_error("FAIL: playback-table.txt(%d): a line that this player does not know: %s" % [number, line])
			return false
	if cases.is_empty():
		failures += 1
		push_error("FAIL: playback-table.txt is missing or empty")
	return not cases.is_empty()


func read_line(line: String, number: int) -> bool:
	var words := line.split(" ", false)
	if words[0] == "case":
		cases.append({"name": words[1], "package": words[2], "handler": [], "steps": [], "differs": {}, "absent": false} if words.size() == 3 else {})
		return words.size() == 3 and words[2] in ["loop", "short", "brief", "pair", "forced", "none"]
	if cases.is_empty():
		return false
	var item := cases[-1]
	match words[0]:
		"on":
			item.handler = [words[1], words[2]] if words.size() == 3 else []
			return words.size() == 3 and words[1].trim_prefix("b.") in ["finished", "signal", "error"] and known(words[2])
		"do":
			var columns := line.split("|")
			var state := columns[1].split(" ", false) if columns.size() == 3 else PackedStringArray()
			if state.size() < 3 or state.size() > 4 or not state[1].begins_with("time=") or not state[2].begins_with("cpu=") or not known(words[1]):
				return false
			if state.size() == 4 and state[3] != "refused" or columns[0].split(" ", false).size() != 2:
				return false
			item.steps.append({"line": number, "made": words[1], "state": state[0], "time": state[1].trim_prefix("time="), "cpu": state[2].trim_prefix("cpu="),
				"call": "refused" if state.size() == 4 else "ok", "events": " ".join(columns[2].split(" ", false))})
			return state[0].trim_suffix("+paused") in STATES + ["deleted"]
		"differs":
			var why := line.find(" : ")
			var equals := line.find("=")
			if words.size() < 4 or equals < 0 or why < equals:
				return false
			var field := words[3].get_slice("=", 0)
			if words[1] == ENGINE:
				item.differs["%d %s" % [int(words[2]), field]] = line.substr(equals + 1, why - equals - 1).strip_edges()
			return field in ["state", "time", "cpu", "call", "events"] and words[1] in ["core", "unreal", "unity", ENGINE] and \
				int(words[2]) >= 1 and int(words[2]) <= item.steps.size()
		"absent":
			item.absent = item.absent or words[1] == ENGINE
			return words.size() > 3 and words[2] == ":"
	return false


func known(call: String) -> bool:
	if call.begins_with("late:"):
		return not call.contains("frame") and not call.trim_prefix("late:").begins_with("late:") and known(call.trim_prefix("late:"))
	var parts := call.trim_prefix("b.").split(":")
	if parts.size() == 2:
		return parts[0] == "stop" or parts[0] == "assign" or parts[0] == "frame" and int(parts[1]) > 0
	return parts[0] in ["start", "stop", "finish", "restart", "pause", "resume", "signal", "prewarm", "break", "delete"]
