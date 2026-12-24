extends SceneTree

# Runs in the project that animation_sample_smoke.gd makes: plays the sample for one round and compares it with the table.

const SAMPLE := "res://addons/liberafx/samples/animations/"
const FEET := {"l": ["foot_l", "toes_l"], "r": ["foot_r", "toes_r"]}
const PLAYING := 2
const BLADE := 0.45 # the trail stands so far below the tip
const NEAR := 0.16 # metres from the dust to the middle of the foot's bones, on the ground

var failures := 0
var skeleton: Skeleton3D
var figure: Node3D
var trail: Node
var trail_id := OS.get_cmdline_user_args()[0]
var known := {} # the particles of the trail so far
var births := {} # frame: how many
var worst := 0.0
var tilt := 0.0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var extras: Dictionary = Importer.table(SAMPLE + "Humanoid.glb")
	var landings := landings_of(extras)
	var cuts := cuts_of(extras)
	var length: float = extras["show"]["length"]
	var sample: Node3D = load(SAMPLE + "effects_in_animations.tscn").instantiate()
	figure = sample.get_node("Figure")
	skeleton = figure.find_child("Skeleton3D")
	trail = sample.get_node("Figure/Blade/Trail")
	var dust := {"l": sample.get_node("Figure/DustLeft"), "r": sample.get_node("Figure/DustRight")}
	var show: AnimationPlayer = sample.get_node("Show")
	var clips: AnimationPlayer = figure.find_child("AnimationPlayer")
	var lags := {} # how long after its time in the table a clip really began: the show starts it, and it stands still for a frame
	root.add_child(sample)
	var states := {"l": -1.0, "r": -1.0}
	var landed: Array = []
	var ranges: Array = []
	var was_active := false
	var before := 0.0
	var frame := 0
	while true:
		await process_frame # what the frame before this one has drawn is still there
		var now := show.current_animation_position
		if now < before or frame > 1000:
			break
		var step := now - before
		if clips.current_animation and clips.current_animation_position > 0.0 and not lags.has(clips.current_animation):
			for shown: Dictionary in extras["show"]["clips"]:
				if shown["clip"] == clips.current_animation:
					lags[shown["clip"]] = now - clips.current_animation_position - shown["from"]
					check(lags[shown["clip"]] > -0.001 and lags[shown["clip"]] < step * 2.01 + 0.001, "%s begins %.3f s late" % [shown["clip"], lags[shown["clip"]]])
		for foot: String in dust:
			var time: float = dust[foot].get_effect_time() if dust[foot].get_state() >= PLAYING else -1.0
			if time >= 0.0 and (states[foot] < 0.0 or time < states[foot]):
				landed.append({"foot": foot, "time": now, "step": step, "place": dust[foot].global_position, "away": away(foot, dust[foot].global_position),
						"size": dust[foot].global_basis.get_scale().x})
			states[foot] = time
		var active: bool = trail.active
		if active != was_active:
			if active:
				ranges.append({"from": now, "to": INF, "frames": 0, "step": step})
			else:
				ranges[-1]["to"] = now
		was_active = active
		var born := look_at_trail()
		if active:
			ranges[-1]["frames"] += 1
			if ranges[-1]["frames"] > 1: # in its first frame an effect shows its time 0, without a birth
				births[frame] = born
		else:
			check(born == 0, "no birth outside the cuts, %d at %.3f s" % [born, now])
		before = now
		frame += 1

	print("%d frames, %d landings, %d cuts; particles at most %.1f mm from the middle of the blade and %.1f degrees beside it" % [frame, landed.size(), ranges.size(), worst * 1000, tilt])
	check(absf(before - length) < 0.05, "one round of %.1f s: %.2f" % [length, before])
	check(landed.size() == landings.size(), "%d landings, dust %d times: %s" % [landings.size(), landed.size(), landed])
	for index in mini(landed.size(), landings.size()):
		var is_: Dictionary = landed[index]
		var should: Dictionary = landings[index]
		var name := "landing %d (%s at %.3f s)" % [index, should["foot"], should["time"]]
		check(is_["foot"] == should["foot"], name + ": the foot")
		check(is_["time"] >= should["time"] + lags[should["clip"]] - 0.001 and is_["time"] - should["time"] - lags[should["clip"]] <= is_["step"] * 1.01 + 0.001, name + ": dust at %.3f s" % is_["time"])
		check(absf(is_["place"].y) < 0.002 and is_["away"] < NEAR, name + ": %.0f mm beside the foot" % (is_["away"] * 1000))
		var there := Vector3(should["place"][0], should["place"][1], should["place"][2] + way_at(extras["show"]["way"], is_["time"]))
		check(there.distance_to(is_["place"]) < 0.01, name + ": dust at %s, not at %s" % [is_["place"], there])
		check(absf(is_["size"] - should["size"]) < 0.001, name + ": size %.2f" % is_["size"])
	check(ranges.size() == cuts.size(), "%d cuts, a trail %d times: %s" % [cuts.size(), ranges.size(), ranges])
	for index in mini(ranges.size(), cuts.size()):
		var is_: Dictionary = ranges[index]
		var name := "cut %d (%.2f to %.2f s)" % [index, cuts[index][0], cuts[index][1]]
		for end: Array in [["from", 0], ["to", 1]]:
			var late: float = is_[end[0]] - cuts[index][end[1]] - lags[cuts[index][2]]
			check(late > -0.001 and late <= is_["step"] * 1.01 + 0.001, name + ": %s %.3f s" % [end[0], is_[end[0]]])
	for at: int in births:
		check(births[at] == 1, "one particle in frame %d of a cut: %d" % [at, births[at]])
	check(worst < 0.01 and tilt < 1.0, "the trail lies on the blade")
	if failures == 0:
		print("PASS: the sample plays")
	quit(mini(failures, 1))


## Every new particle of the trail lies in the middle of the blade and keeps its direction (red, green and blue; an effect looks along -Z).
func look_at_trail() -> int:
	var values: PackedFloat64Array = trail._test_read_cpu_particles(trail_id)
	var origin: PackedFloat64Array = trail.get_effect_origin() # the positions are relative to it
	var born := 0
	var tip := global_pose("weapon_tip_r")
	var along := (tip - global_pose("weapon_r")).normalized()
	var now := {}
	for at in range(0, values.size(), 10):
		now[values[at]] = true
		if known.has(values[at]):
			continue
		born += 1
		var place := Vector3(values[at + 1] + origin[0], values[at + 2] + origin[1], origin[2] - values[at + 3])
		var direction := Vector3(values[at + 4], values[at + 5], -values[at + 6])
		worst = maxf(worst, place.distance_to(tip - along * BLADE))
		tilt = maxf(tilt, rad_to_deg(direction.angle_to(along)))
	known = now
	return born


func global_pose(bone: String) -> Vector3:
	return skeleton.global_transform * skeleton.get_bone_global_pose(skeleton.find_bone(bone)).origin


func away(foot: String, place: Vector3) -> float:
	var middle := (global_pose(FEET[foot][0]) + global_pose(FEET[foot][1])) / 2
	return Vector2(middle.x - place.x, middle.z - place.z).length()


## The clips of the show: while the next one comes in, the feet of the one before it still land.
func landings_of(extras: Dictionary) -> Array:
	var found := []
	for shown: Dictionary in extras["show"]["clips"]:
		var clip: Dictionary = extras["clips"][shown["clip"]]
		var round := 0.0
		while round == 0.0 or shown["clip"] == "Walk" and shown["from"] + round < shown["to"]:
			for landing: Dictionary in clip.get("landings", []):
				if shown["from"] + round + landing["time"] < shown["to"]:
					found.append({"clip": shown["clip"], "time": shown["from"] + round + landing["time"], "place": landing["place"], "foot": landing["foot"], "size": landing["size"]})
			round += 64 / 60.0
	return found


## How far the figure has come along Z.
func way_at(way: Array, time: float) -> float:
	var next := 1
	while next < way.size() - 1 and way[next]["time"] <= time:
		next += 1
	return lerpf(way[next - 1]["z"], way[next]["z"], inverse_lerp(way[next - 1]["time"], way[next]["time"], time))


func cuts_of(extras: Dictionary) -> Array:
	var found := []
	for shown: Dictionary in extras["show"]["clips"]:
		for cut: Dictionary in extras["clips"][shown["clip"]].get("trail", []):
			found.append([shown["from"] + cut["from"], shown["from"] + cut["to"], shown["clip"]])
	return found


func check(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)


class Importer:
	## The extras of the scene, and those of the clips by name.
	static func table(path: String) -> Dictionary:
		var file := FileAccess.open(path, FileAccess.READ)
		file.seek(12)
		var length := file.get_32()
		file.get_32()
		var model: Dictionary = JSON.parse_string(file.get_buffer(length).get_string_from_utf8())
		var clips := {}
		for clip: Dictionary in model["animations"]:
			clips[clip["name"]] = clip.get("extras", {}) if clip.get("extras") != null else {}
		var found: Dictionary = model["scenes"][0]["extras"]
		found["clips"] = clips
		return found
