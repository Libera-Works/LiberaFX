extends SceneTree

# #385: what the plugin keeps between effects does not grow, and is gone when the game ends.
#   - rounds: an effect with compute topologies starts and stops six times. Each start makes a local RenderingDevice with its
#     own compiled shaders; the shaders of the devices that are gone are not kept.
#   - quit: per kind of effect, a Godot of its own (this script again, with "-- child") with --verbose plays it, stops it and
#     quits at once, before anything held for the next effect runs out. Godot reports no object and no RID that was left.
const KINDS := ["none", "gpu-procedural-model", "gpu-scene-depth", "trail", "fluid-only", "Fluid3DSmoke", "post-process"]
const ROUNDS := 6
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var words := OS.get_cmdline_user_args()
	if words.has("child"):
		if words[-1] != "none":
			await play(words[-1])
		print("CHILD played ", words[-1])
		leave.call_deferred(0)
		return
	await rounds()
	for kind: String in KINDS:
		quits_clean(kind)
	if failures == 0:
		print("PASS: Godot leaves nothing behind: %d rounds of a local device, a quit right after %s" % [ROUNDS, ", ".join(KINDS)])
	leave.call_deferred(1 if failures else 0)


# From the idle queue: a coroutine that is still running when the tree ends is itself left over.
func leave(code: int) -> void:
	quit(code)


func play(name: String) -> int:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(effect)
	if name == "trail":
		effect.topology_backend = 1 # the kernels on a local device
	if name == "post-process":
		root.add_child(ClassDB.instantiate("LiberaPostProcessController"))
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	if name == "gpu-scene-depth":
		bytes[28] = 0 # as in scene_depth_smoke: a manually ended root
	check(effect._play_package(bytes) == 0, "%s plays: %s" % [name, effect.get_gpu_error()])
	for frame in 12:
		await process_frame
	if name == "trail":
		check(int(effect.get_topology_ribbons().compute_updates) > 0, "trail: the kernels ran")
	effect.stop()
	effect.queue_free()
	for frame in 3:
		await process_frame
	return OK


func rounds() -> void:
	var probe: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(probe)
	await play("trail")
	var kept := [int(probe.call("_test_shader_cache").entries)]
	for round in ROUNDS - 1:
		await play("trail")
		kept.append(int(probe.call("_test_shader_cache").entries))
	print("leftovers_smoke: compiled shaders kept after each round: ", kept)
	check(kept.max() == kept[0], "no round adds to the compiled shaders that are kept: %s" % [kept])
	probe.free()


func quits_clean(kind: String) -> void:
	var output := []
	var code: int = load("res://liberafx_test_child.gd").run(["--path", ProjectSettings.globalize_path("res://"), "--verbose",
		"--rendering-method", RenderingServer.get_current_rendering_method(),
		"--rendering-driver", RenderingServer.get_current_rendering_driver_name(), "--fixed-fps", "60",
		"--script", "res://leftovers_smoke.gd", "--", "child", kind], output)
	var text := "".join(output)
	check(code == 0 and text.contains("CHILD played " + kind), "%s: the game plays it and ends with 0: %d" % [kind, code])
	var left := {}
	for line in text.split("\n"):
		if line.begins_with("Leaked instance: "):
			var type := line.get_slice(" ", 2).get_slice(":", 0)
			left[type] = int(left.get(type, 0)) + 1
		elif line.contains(" leaked") or line.contains("invalid ID"):
			left[line.strip_edges()] = 1
	check(left.is_empty(), "%s: nothing is left at the end: %s" % [kind, left])
