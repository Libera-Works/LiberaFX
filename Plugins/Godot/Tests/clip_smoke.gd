extends SceneTree

# #370 (docs/design/clips.md §6): an AnimationPlayer keys `active` of a LiberaFxEffect. For each way a range can end: how
# often it began and ended, the reason and the progress the script gets, and that the effect fades out afterwards. The same
# table as Unity's LiberaClipVerification and Unreal's Libera.Runtime.Clips. Fixture: finish-cpu-rockets.lfxp (8 CPU rockets
# with sparks, and particles of 2 s). The animation "swing" is 0.6 s long with the range 0.1 to 0.4 s.

const UNKNOWN := 0
const REACHED_END := 1
const INTERRUPTED := 3
const JUMPED := 4
const OWNER_GONE := 5
const PLAYING := 2
const ENDING := 3
const ON := 0.1
const OFF := 0.4

# What a project writes: the effect with a function of its own for the end.
const SCRIPT := """extends LiberaFxEffect
var log: Array
var keep := false
var state_at_end := -1
func _clip_ending(reason: int, progress: float) -> bool:
	log.append([reason, progress])
	state_at_end = get_state()
	return keep
"""

var failures := 0
var script_: GDScript
var package_: Resource
var effect: Variant
var player: AnimationPlayer
var scene: Node3D
var ends: Array = []
var signals: Array = []
var begins := 0
var generation := -1


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	script_ = GDScript.new()
	script_.source_code = SCRIPT
	check(script_.reload() == OK, "a script can extend LiberaFxEffect")
	package_ = load("res://liberafx_package.gd").new()
	package_.package_bytes = FileAccess.get_file_as_bytes("res://finish-cpu-rockets.lfxp")

	await row("the range ends", func(): pass, [REACHED_END], 1.0)
	await row("a continuous track", func(): pass, [REACHED_END], 1.0, "smooth")
	await row("backwards", func(): pass, [REACHED_END], 1.0, "backwards")
	await row("a range without an end lasts as long as the animation", func(): pass, [REACHED_END], 1.0, "open")
	await row("the queue goes on after the animation", func(): player.queue("other"), [REACHED_END], 1.0, "open")
	await row("stop", func(): player.stop(), [INTERRUPTED], 0.5)
	await row("another animation", func(): player.play("other"), [INTERRUPTED], 0.5)
	await row("another animation, with a blend", func(): player.play("other", 0.3), [INTERRUPTED], 0.5)
	await row("a jump out of the range", func(): player.seek(0.5, true), [JUMPED], 0.5)
	await row("a jump out of the range without an update", func(): player.seek(0.5), [JUMPED], 0.5)
	await row("a jump inside the range", func(): player.seek(0.3, true), [REACHED_END], 1.0)
	await row("a pause and on again", func(): await pause(), [REACHED_END], 1.0)
	await row("speed 0 and on again", func(): await hold(), [REACHED_END], 1.0)
	await row("the same animation again", func(): player.play("swing"), [REACHED_END], 1.0)
	await row("the game sets active", func(): effect.active = false, [UNKNOWN], 0.5)
	await row("the player is freed", func(): player.queue_free(), [OWNER_GONE], 0.5)
	await row("the player moves to another parent", func(): player.reparent(root), [REACHED_END], 1.0)
	await row("without clip_player", func(): pass, [UNKNOWN], 0.0, "swing", false)
	await owner_gone()
	await off_outside()
	await loops()
	await long_loops()
	await handled()
	await again()
	if failures == 0:
		print("PASS: Godot clips: an animation plays and ends the effect, and the script hears why")
	quit(1 if failures > 0 else 0)


# Plays an animation, does something in the middle of the range, and compares what the script heard.
func row(what: String, act: Callable, reasons: Array, progress: float, name := "swing", watched := true) -> void:
	build(watched)
	if name == "backwards":
		player.play_backwards("swing")
	else:
		player.play(name)
	while begins == 0 and scene.is_inside_tree():
		await frame()
	check(effect.get_state() == PLAYING and effect.active, what + ": the effect plays in the range")
	for index in 9: # half of the range at 60 steps a second
		await frame()
	await act.call()
	var frames := 0
	while ends.is_empty() and frames < 90:
		await frame()
		frames += 1
	check(ends.size() == 1 and [ends[0][0]] == reasons and absf(ends[0][1] - progress) < 0.09,
		"%s: [reason, progress] %s, wanted %s and %s" % [what, ends, reasons, progress])
	check(signals == ends, what + ": the signal clip_ended says the same: " + str(signals))
	check(begins == 1 and effect.state_at_end == PLAYING and effect.get_state() == ENDING and not effect.active,
		"%s: played %d times, then the effect fades out (%d)" % [what, begins, effect.get_state()])
	print("OBS: %s: %s" % [what, ends])
	await clear()


func pause() -> void:
	player.pause()
	for index in 30:
		await frame()
	check(ends.is_empty() and effect.active, "a paused animation does not end the range")
	player.play()


func hold() -> void:
	player.speed_scale = 0.0
	for index in 30:
		await frame()
	check(ends.is_empty() and effect.active, "an animation at speed 0 does not end the range")
	player.speed_scale = 1.0


func owner_gone() -> void:
	for way in ["queue_free of the scene", "free of the scene", "queue_free of the effect", "remove_child"]:
		build()
		player.play("swing")
		for index in 12:
			await frame()
		check(ends.is_empty() and begins == 1, way + ": in the range")
		match way:
			"queue_free of the scene": scene.queue_free()
			"free of the scene": scene.free()
			"queue_free of the effect": effect.queue_free()
			"remove_child": scene.remove_child(effect)
		for index in 3:
			await process_frame
		check(ends.size() == 1 and ends[0][0] == OWNER_GONE, "%s: the owner is gone, once: %s" % [way, ends])
		if way == "remove_child":
			check(effect.get_state() == 0, "remove_child stops the effect")
			effect.free()
		if is_instance_valid(scene):
			await clear()
	build()
	player.play("swing")
	for index in 12:
		await frame()
	effect.reparent(root)
	effect.clip_player = effect.get_path_to(player)
	await frame()
	check(ends.is_empty() and effect.active, "reparent goes on")
	effect.reparent(scene)
	await clear()


# active changes between remove_child and add_child in one frame: false ends the range, true after it begins another.
func off_outside() -> void:
	for again in [false, true]:
		var what := "active off%s outside the tree" % (" and on" if again else "")
		build()
		player.play("swing")
		for index in 12:
			await frame()
		check(ends.is_empty() and begins == 1, what + ": in the range")
		scene.remove_child(effect)
		effect.active = false
		check(ends.size() == 1 and ends[0][0] == UNKNOWN and signals == ends, "%s ends the range at once: %s, %s" % [what, ends, signals])
		if again:
			effect.active = true
		scene.add_child(effect)
		for index in 3:
			await frame()
		check(effect.active == again and effect.get_state() == (PLAYING if again else ENDING) and begins == (2 if again else 1),
			"%s: state %d, begun %d times" % [what, effect.get_state(), begins])
		effect.active = false
		effect.active = true
		check(player.get_signal_connection_list("mixer_applied").size() == 1, what + ": it listens to the player once")
		await clear()
	build() # before its first time in a tree nothing has begun, so nothing ends
	scene.remove_child(effect)
	effect.active = false
	effect.free()
	effect = ClassDB.instantiate("LiberaFxEffect")
	effect.clip_ended.connect(func(_reason: int, _progress: float) -> void: fail_first())
	effect.active = true
	effect.active = false
	effect.free()
	await clear()


func fail_first() -> void:
	check(false, "a range that never began does not end")


# A range that is shorter than the loop ends in each round; one without an end goes on through the seam.
func loops() -> void:
	build()
	player.play("loop")
	while ends.size() < 3:
		await frame()
	check(begins == 3 and ends.all(func(end: Array) -> bool: return end[0] == REACHED_END), "a loop plays each round: %d, %s" % [begins, ends])
	player.stop()
	await clear()
	build()
	player.play("loop_open")
	for index in 60:
		await frame()
	check(begins == 1 and ends.is_empty(), "a range without an end goes on in a loop: %d, %s" % [begins, ends])
	player.stop()
	check(ends.size() == 1 and ends[0][0] == INTERRUPTED, "and ends with it: %s" % [ends])
	await clear()


# #456: a looping animation whose frames are longer than the range: they jump over its start, its end or both, and over the end
# of the loop. One end in each round, and nothing plays on. The player's speed makes the frames long: 14 is 0.23 s of the animation.
func long_loops() -> void:
	for speed: float in [1.0, 14.0]:
		for part: Array in [["inside", 0.4, 0.7], ["shorter than a frame", 0.45, 0.5], ["to the end of the loop", 0.7, -1.0], ["from its start", 0.0, 0.3]]:
			var what := "a loop at speed %d, %s" % [speed, part[0]]
			build()
			var keyed := animation(part[1], part[2], 1.0, true)
			if part[2] < 0.0: # the next round turns it off
				keyed.track_insert_key(0, 0.0, false)
			player.get_animation_library("").add_animation("long", keyed)
			player.speed_scale = speed
			player.play("long")
			var rounds := 0
			var before := 0.0
			while rounds < 5:
				await frame()
				var now := player.current_animation_position
				rounds += 1 if now < before else 0
				before = now
			print("OBS: %s: %d ends in %d rounds, active %s: %s" % [what, ends.size(), rounds, effect.active, ends])
			var late: bool = part[1] == 0.0 # the range of this round has begun, and may be over
			check(ends.size() == rounds or late and ends.size() == rounds + 1, "%s: one end in each round" % what)
			check(ends.all(func(end: Array) -> bool: return end[0] == REACHED_END), "%s: each range reaches its end: %s" % [what, ends])
			player.stop()
			await frame()
			check(not effect.active and effect.get_state() != PLAYING, what + ": nothing plays on")
			await clear()


# The script returns true: it has ended the effect itself, so nothing else does.
func handled() -> void:
	build()
	effect.keep = true
	player.play("swing")
	while ends.is_empty():
		await frame()
	check(effect.get_state() == PLAYING and not effect.active, "true from the script: the effect plays on")
	await clear()


# The next range begins from its start, also while the last one fades.
func again() -> void:
	build()
	for index in 2:
		player.play("swing")
		while ends.size() <= index:
			await frame()
		check(begins == index + 1 and effect.get_state() == ENDING, "range %d played and fades" % index)
		player.stop()
	await clear()


func build(watched := true) -> void:
	ends = []
	signals = []
	begins = 0
	scene = Node3D.new()
	effect = ClassDB.instantiate("LiberaFxEffect")
	effect.set_script(script_)
	effect.log = ends
	effect.name = "Effect"
	effect.autoplay = false
	effect.package = package_
	effect.clip_ended.connect(func(reason: int, progress: float) -> void: signals.append([reason, progress]))
	player = AnimationPlayer.new()
	player.name = "Player"
	var library := AnimationLibrary.new()
	library.add_animation("swing", animation(ON, OFF, 0.6))
	library.add_animation("smooth", animation(0.0, 0.8, 0.9, false, Animation.UPDATE_CONTINUOUS))
	library.add_animation("open", animation(ON, -1.0, 0.4))
	library.add_animation("loop", animation(ON, 0.2, 0.3, true))
	library.add_animation("loop_open", animation(ON, -1.0, 0.3, true))
	library.add_animation("other", animation(-1.0, -1.0, 0.5))
	player.add_animation_library("", library)
	scene.add_child(effect)
	scene.add_child(player)
	if watched:
		effect.clip_player = NodePath("../Player")
	generation = effect.get_playback_generation()
	root.add_child(scene)


func animation(on: float, off: float, length: float, loop := false, mode := Animation.UPDATE_DISCRETE) -> Animation:
	var result := Animation.new()
	result.length = length
	result.loop_mode = Animation.LOOP_LINEAR if loop else Animation.LOOP_NONE
	if on >= 0.0:
		var track := result.add_track(Animation.TYPE_VALUE)
		result.track_set_path(track, "Effect:active")
		result.value_track_set_update_mode(track, mode)
		result.track_insert_key(track, on, true)
		if off >= 0.0:
			result.track_insert_key(track, off, false)
	return result


func frame() -> void:
	await process_frame
	if is_instance_valid(effect) and effect.is_playing() and effect.get_playback_generation() != generation:
		generation = effect.get_playback_generation()
		if effect.active:
			begins += 1


func clear() -> void:
	if is_instance_valid(player) and player.get_parent() != scene:
		player.queue_free()
	scene.queue_free()
	await process_frame
	await process_frame


func check(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)
