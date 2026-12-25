extends SceneTree

# #390: a server without graphics (--headless) plays effects and hears their Signals at the same steps as a game that draws.
# This script runs twice, headless and (as no_graphics_drawn_smoke) in a window, against the same table. Unity's
# LiberaNoGraphicsVerification has the same rows. A row: the package, the step after which the game acts, what it does
# ("finish" or a Signal name), the Signal's value, the steps to play, and what must be heard as "step:Signal" and "step:state".
const STEP := 1.0 / 60.0
const STATES := ["Idle", "Loading", "Playing", "Ending", "Finished", "Failed"]
const ROWS := [
	["scope-life", 0, "", null, 45, "12:innerGone 16:played 30:heldEnded 36:outerGone 41:afterGone"],
	["SignalBindings", 4, "Ping", null, 10, "1:One 1:Two 5:Pong"],
	["RootGameIo", 4, "trigger", null, 10, "5:finished"],
	["StartSignalOver", 0, "", null, 5, "1:born 1:Finished"],
	["ElementHits", 4, "HitFire", Vector3(1, 0, 0), 40, ""], # its hit is made of sprites
	# A life ends here exactly between two steps: Unity's frame time is a float, and there it ends at 120.
	["finish-cpu-rockets", 30, "finish", null, 150, "31:Ending 121:Finished"],
	# GPU particles and a fluid: only they do not run. The effect waits for them by time.
	["finish-auto", 0, "", null, 40, "1:Ending 32:finished 32:Finished"],
	["finish-gpu-rockets-auto", 0, "", null, 250, "1:Ending 245:Finished"],
	["cold-fuel", 0, "", null, 20, ""],
	["flow-map-many", 0, "", null, 20, ""], # a server has no texture for its Flow Maps
	# Reads the Scene Depth, so a run without graphics warns: once, however often it plays.
	["cpu-scene-depth-hit", 0, "", null, 20, "1:hit"],
	["cpu-scene-depth-hit", 0, "", null, 20, "1:hit"],
]
const WARNING := "cpu-scene-depth-hit: There is no graphics device, so these values from the GPU stay empty: Scene Depth. " + \
	"An output that depends on them sends 0 or \"no hit\". The outputs of this effect: hit."

const FLUID_WARNING := "flow-map-many: There is no graphics device, so these values from the GPU stay empty: Fluid Field."

class Warnings:
	extends Logger
	var list: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _notify: bool,
			_type: int, _backtraces: Array[ScriptBacktrace]) -> void:
		var text := rationale if rationale != "" else code
		if text.contains("no graphics device"): list.append(text)

var warnings := Warnings.new()
var failures := 0
var drawn := 0 # the most scene nodes that one row made to draw with


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 8)
	camera.make_current()
	OS.add_logger(warnings)
	for row: Array in ROWS:
		await play(row)
	refused()
	OS.remove_logger(warnings)
	var headless := DisplayServer.get_name() == "headless"
	check(warnings.list.size() == (2 if headless else 0) and (not headless or
		warnings.list[0].ends_with(FLUID_WARNING) and warnings.list[1].ends_with(WARNING)), "warnings: %s" % [warnings.list])
	check((drawn == 0) == headless, "nodes made to draw: %d" % drawn)
	if failures == 0:
		print("PASS: effects play and send their Signals, display %s" % DisplayServer.get_name())
	quit(1 if failures > 0 else 0)


func play(row: Array) -> void:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % row[0])
	check(not bytes.is_empty(), "%s.lfxp is staged" % row[0])
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.name = row[0]
	root.add_child(effect)
	var heard: Array[String] = []
	var step := [0]
	effect.signal_received.connect(func(event: RefCounted) -> void: heard.append("%d:%s" % [step[0], event.name]))
	if row[0] == "flow-map-many" and DisplayServer.get_name() != "headless":
		effect.set_texture_binding("/Game/FX/T_FlowMapFixture.T_FlowMapFixture", ImageTexture.create_from_image(Image.create_empty(2, 2, false, Image.FORMAT_RGBAF)))
	check(effect._play_package(bytes) == 0, "%s plays: %s" % [row[0], effect.get_gpu_error()])
	effect.set_process_internal(false)
	var state: int = effect.get_state()
	for index in int(row[4]):
		step[0] = index + 1
		if not effect.is_playing(): break
		check(effect._advance(STEP) == 0, "%s, step %d: %s" % [row[0], step[0], effect.get_gpu_error()])
		drawn = maxi(drawn, int(effect.get_render_stats().get("effect_scope_nodes", 0)))
		if effect.get_state() != state:
			state = effect.get_state()
			heard.append("%d:%s" % [step[0], STATES[state]])
		if step[0] == row[1]:
			var result: int = effect.finish() if row[2] == "finish" else \
				effect.send_signal(row[2]) if row[3] == null else effect.send_signal(row[2], row[3])
			check(result == 0, "%s takes %s: %d" % [row[0], row[2], result])
		if step[0] % 15 == 0: await process_frame
	check(" ".join(heard) == row[5], "%s: heard '%s', not '%s'" % [row[0], " ".join(heard), row[5]])
	effect.free()


# GPU particles that live forever in an effect that ends when idle: refused with and without graphics, for the same reason.
func refused() -> void:
	var bytes := FileAccess.get_file_as_bytes("res://finish-forever.lfxp")
	check(not bytes.is_empty(), "finish-forever.lfxp is staged")
	bytes[28] = 1 # End automatically when idle
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(effect)
	var result: int = effect._play_package(bytes)
	check(result != 0 and effect.get_gpu_error().contains("no known longest lifetime"), "an effect without an end is refused: %d, %s" % [result, effect.get_gpu_error()])
	effect.free()


func check(condition: bool, message: String) -> void:
	if condition: return
	push_error("FAIL: " + message)
	failures += 1
