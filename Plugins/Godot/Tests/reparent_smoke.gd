extends SceneTree

# #290: an effect survives when its node is in the tree again within the same frame (reparent, or remove_child and
# add_child) and reports the new parent as a jump of the owner; a node that stays out stops at the end of that frame.
# Fixtures: Reattach.lfxp (Owner Discontinuity: Then -> Output Signal "jumped", Kind -> Output Property "kind"; Input Signal
# "trigger" -> Output Signal "heard"), gpu-procedural-model.lfxp (GPU nodes under the effect), and
# gpu-point-set-library-soft.lfxbundle (one soft library slot, for Loading). GPU packages: not headless.

const Libraries := preload("res://liberafx_library_import.gd")
const PackageScript := preload("res://liberafx_package.gd")
const IDLE := 0
const LOADING := 1
const PLAYING := 2
const REATTACH := -1.0

var failures := 0
var heard: Array[String] = []
var home: Node3D
var away: Node3D


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	home = Node3D.new()
	away = Node3D.new()
	root.add_child(home)
	root.add_child(away)
	away.position = Vector3(5, 0, 0)
	await while_playing()
	await detection_off()
	await deferred_and_physics()
	await while_paused()
	await while_loading()
	await in_a_handler()
	await with_gpu_nodes()
	await not_added_again()
	await not_added_again_in_a_paused_tree()
	await freed_outside()
	if failures == 0:
		print("PASS: Godot reparent: playing, paused, Loading, in a handler, GPU nodes, not added again, freed")
	quit(1 if failures > 0 else 0)


func while_playing() -> void:
	var effect: Variant = await started()
	var generation: int = effect.get_playback_generation()
	var time: float = effect.get_effect_time()
	check(time > 0.0 and heard.is_empty(), "plays, no jump yet: %s" % [heard])
	effect.reparent(away, false)
	check(effect.get_state() == PLAYING, "plays on inside the call")
	await frames(3)
	check(effect.get_state() == PLAYING and effect.get_playback_generation() == generation and effect.get_effect_time() > time,
		"reparent: the same play goes on: state %d" % effect.get_state())
	check(heard == ["jumped"] and is_equal_approx(effect.get_property("kind"), REATTACH),
		"the new parent is one jump of kind -1: %s, %s" % [heard, effect.get_property("kind")])
	heard.clear()
	away.remove_child(effect)
	check(effect.is_playing(), "out of the tree, the frame is not over")
	home.add_child(effect)
	await frames(3)
	check(effect.get_playback_generation() == generation and effect.is_playing() and heard == ["jumped"],
		"remove_child and add_child: %s" % [heard])
	heard.clear()
	home.remove_child(effect)
	home.add_child(effect)
	await frames(3)
	check(effect.get_playback_generation() == generation and effect.is_playing() and heard.is_empty(),
		"back under the same parent is no jump: %s" % [heard])
	effect.free()


func detection_off() -> void:
	var effect: Variant = await started()
	effect.detect_reattach = false
	effect.reparent(away, false)
	await frames(3)
	check(effect.is_playing() and heard.is_empty(), "detect_reattach off: plays on without a jump: %s" % [heard])
	effect.free()


# The game's own add_child comes later in the same frame: deferred, or in the process step after a physics step.
func deferred_and_physics() -> void:
	var effect: Variant = await started()
	var generation: int = effect.get_playback_generation()
	home.remove_child(effect)
	away.add_child.call_deferred(effect)
	await frames(3)
	check(effect.is_playing() and effect.get_playback_generation() == generation and heard == ["jumped"],
		"a deferred add_child: %s" % [heard])
	heard.clear()
	await physics_frame
	var frame := Engine.get_process_frames()
	away.remove_child(effect)
	await process_frame
	if check(Engine.get_process_frames() == frame, "the process step of the same frame"):
		home.add_child(effect)
		await frames(3)
		check(effect.is_playing() and effect.get_playback_generation() == generation and heard == ["jumped"],
			"removed in the physics step: %s" % [heard])
	effect.free()


func while_paused() -> void:
	var effect: Variant = await started()
	effect.paused = true
	var time: float = effect.get_effect_time()
	effect.reparent(away, false)
	await frames(3)
	check(effect.paused and effect.get_state() == PLAYING and effect.get_effect_time() == time and heard.is_empty(),
		"paused: stays paused where it was: %s" % [heard])
	effect.paused = false
	await frames(3)
	check(effect.get_effect_time() > time and heard == ["jumped"], "it goes on and reports the jump then: %s" % [heard])
	effect.free()


func while_loading() -> void:
	var extracted := Libraries.extract_bundle("res://effects/reparent.lfxbundle", FileAccess.get_file_as_bytes(
		"res://gpu-point-set-library-soft.lfxbundle"), "res://libera_reparent_" + str(Time.get_ticks_usec()))
	if not check(not extracted.is_empty(), "the bundle holds a library"):
		return
	var bytes: PackedByteArray = extracted["package"]
	var package := package_of(bytes)
	var effect: Variant = effect_of(package)
	check(effect.play() == 0 and effect.get_state() == LOADING, "Loading while the library is not bound")
	effect.reparent(away, false)
	await frames(3)
	check(effect.get_state() == LOADING, "reparent: still Loading: %d" % effect.get_state())
	effect.paused = true # what it plays is short: held at its start, its state does not depend on how soon it is looked at
	package.soft_libraries = Libraries.bind("reparent.lfxbundle", bytes, {}, extracted["libraries"])
	await frames(3)
	check(effect.get_state() == PLAYING and effect.get_parent() == away and effect.get_effect_time() == 0.0,
		"it starts under the new parent: %d %s" % [effect.get_state(), effect.get_gpu_error()])
	effect.paused = false
	await frames(1)
	check(effect.get_effect_time() > 0.0, "and goes on: %f" % effect.get_effect_time())
	effect.stop()
	package.soft_libraries = Array([], TYPE_OBJECT, "Resource", null)
	check(effect.play() == 0 and effect.get_state() == LOADING, "Loading again: %d" % effect.get_state())
	away.remove_child(effect)
	await frames(2)
	check(effect.get_state() == IDLE, "not added again: the wait is over: %d" % effect.get_state())
	effect.free()


func in_a_handler() -> void:
	for deferred: bool in [false, true]:
		var effect: Variant = await started()
		var generation: int = effect.get_playback_generation()
		effect.signal_received.connect(func(event: RefCounted) -> void:
			if event.name != "heard" or effect.get_parent() != home:
				return
			if deferred:
				home.remove_child(effect)
				away.add_child.call_deferred(effect)
			else:
				effect.reparent(away, false))
		check(effect.send_signal("trigger") == 0 and effect.send_signal("trigger") == 0, "two Signals")
		for frame in 4:
			await process_frame
			if heard.has("jumped"):
				break
		check(effect.get_parent() == away and effect.is_playing() and effect.get_playback_generation() == generation,
			"a handler reparents (deferred: %s)" % deferred)
		check(heard.count("heard") == 2 and heard.count("jumped") == 1, "every Signal and the jump: %s" % [heard])
		effect.free()


func with_gpu_nodes() -> void:
	var effect: Variant = effect_of(package_of(FileAccess.get_file_as_bytes("res://gpu-procedural-model.lfxp")))
	check(effect.play() == 0, "a GPU package plays: " + effect.get_gpu_error())
	await frames(3)
	var gpu: Node = effect.get_node_or_null("LiberaFxGpuRoot")
	if check(gpu != null, "it has GPU nodes"):
		var id := gpu.get_instance_id()
		effect.reparent(away, false)
		await frames(3)
		check(effect.is_playing() and is_instance_id_valid(id) and gpu.is_inside_tree() and effect.get_gpu_error() == "",
			"the GPU nodes go along: " + effect.get_gpu_error())
		away.remove_child(effect)
		await frames(3)
		check(effect.get_state() == IDLE and not is_instance_id_valid(id) and effect.get_child_count() == 0,
			"not added again: the GPU nodes are gone: %d children" % effect.get_child_count())
	effect.free()


func not_added_again() -> void:
	var effect: Variant = await started()
	var generation: int = effect.get_playback_generation()
	home.remove_child(effect)
	check(effect.is_playing(), "until the frame ends")
	await process_frame
	check(effect.get_state() == IDLE and not effect.is_playing(), "stops at the end of the frame: %d" % effect.get_state())
	away.add_child(effect)
	await frames(3)
	check(effect.get_state() == IDLE and heard.is_empty(), "added in a later frame: stays stopped")
	check(effect.play() == 0 and effect.is_playing() and effect.get_playback_generation() > generation, "and can play again")
	effect.free()


# The effect itself does not process then; the shared world does.
func not_added_again_in_a_paused_tree() -> void:
	var effect: Variant = await started()
	paused = true
	home.remove_child(effect)
	await process_frame
	check(effect.get_state() == IDLE, "a paused tree: stops at the end of the frame too: %d" % effect.get_state())
	paused = false
	effect.free()


# Freed before the end of the frame: outside the tree, with its parent, and by queue_free.
func freed_outside() -> void:
	var effect: Variant = await started()
	home.remove_child(effect)
	effect.free()
	var holder := Node3D.new()
	home.add_child(holder)
	effect = await started()
	effect.reparent(holder, false)
	home.remove_child(holder)
	holder.free()
	check(not is_instance_valid(effect), "freed with its parent")
	effect = await started()
	home.remove_child(effect)
	effect.queue_free()
	await frames(3)
	check(not is_instance_valid(effect), "queue_free outside the tree")


func started() -> Variant:
	var effect: Variant = effect_of(package_of(FileAccess.get_file_as_bytes("res://Reattach.lfxp")))
	check(effect.play() == 0, "play: " + effect.get_gpu_error())
	await frames(3)
	heard.clear()
	effect.signal_received.connect(func(event: RefCounted) -> void: heard.append(event.name))
	return effect


func effect_of(package: Resource) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package
	home.add_child(effect)
	return effect


func package_of(bytes: PackedByteArray) -> Resource:
	var package: Resource = PackageScript.new()
	package.package_bytes = bytes
	return package


func frames(count: int) -> void:
	for frame in count:
		await process_frame


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
