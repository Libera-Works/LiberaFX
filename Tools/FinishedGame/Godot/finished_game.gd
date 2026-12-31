extends Node3D
## The game that Tools/Test-GodotFinishedGame.py exports: it plays the effects of its scene one after the other, takes pictures and quits.
## After --: the folder for the pictures and results.json. Without a screen (--headless) it plays without pictures.

const MODULES := {"Distortion": 1, "RadialBlur": 2, "ChromaticAberration": 3, "Negative": 4, "Vignette": 5, "Flash": 6}

class Ear extends Logger:
	var said: PackedStringArray = []
	func _log_error(_function: String, file: String, line: int, code: String, rationale: String, _editor: bool, type: int, _traces: Array[ScriptBacktrace]) -> void:
		said.append("%s: %s %s (%s:%d)" % [["Error", "Warning", "Error", "Error"][type], code, rationale, file, line])

## The shots of Tools/FinishedGame/shots.json, as text.
@export_multiline var shots := ""

var ear := Ear.new()
var folder := ""
var longest := 0.0
var pictures := []
var screen := DisplayServer.get_name() != "headless"


func _init() -> void:
	OS.add_logger(ear)


func _ready() -> void:
	folder = OS.get_cmdline_user_args()[0]
	await frames(10)
	var list: Array = JSON.parse_string(shots)
	for index in list.size():
		await play(list[index], $Effects.get_child(index), "%02d-%s" % [index, $Effects.get_child(index).name])
	var results := {"renderer": RenderingServer.get_current_rendering_method() if screen else "headless", "template": OS.has_feature("template"),
			"release": not OS.is_debug_build(), "engine": Engine.get_version_info()["string"], "pictures": pictures, "said": Array(ear.said)}
	FileAccess.open(folder.path_join("results.json"), FileAccess.WRITE).store_string(JSON.stringify(results, "\t"))
	get_tree().quit()


func play(shot: Dictionary, effect: Node, title: String) -> void:
	$Camera.look_at_from_position(at(shot["eye"]), at(shot["look"]))
	only("")
	await frames(5)
	await take(title + "-empty.png")
	var said := await begin(effect)
	var first := longest
	if shot.has("signal"):
		var sent: int = effect.send_signal(shot["signal"], effect.global_position + at(shot["signalAt"]))
		if sent != 0:
			ear.said.append("Error: send_signal(%s) said %d" % [shot["signal"], sent])
	var frame := 10
	var times: Array = shot["times"]
	for index in times.size():
		await frames(roundi(times[index] * 60) - frame)
		frame = roundi(times[index] * 60)
		for module: String in shot.get("modules", [""]):
			only(module)
			if module != "":
				await frames(3)
			var file := "%s-%s.png" % [title, module if module != "" else str(index)]
			await take(file)
			pictures.append({"shot": str(effect.name), "file": file, "empty": title + "-empty.png", "play": said, "state": effect.get_state(),
					"gpuError": str(effect.get_gpu_error()), "firstMilliseconds": first})
	effect.stop()
	await frames(20)
	await begin(effect)   # the same again: the difference is what only the first play had to wait for
	effect.stop()
	await frames(20)
	pictures[-1]["againMilliseconds"] = longest


## Plays the effect: what play says, and the longest of the first ten frames.
func begin(effect: Node) -> String:
	await get_tree().process_frame
	longest = 0.0
	var before := Time.get_ticks_usec()
	var said := str(effect.play())
	for frame in 10:
		await get_tree().process_frame
		var now := Time.get_ticks_usec()
		longest = maxf(longest, (now - before) / 1000.0)
		before = now
	return said


## Every module of the post process, or one alone.
func only(module: String) -> void:
	for each: String in MODULES:
		$Controller.set_module_weight(MODULES[each], 1.0 if module == "" or module == each else 0.0)


## Effect space (X right, Y up, Z forward) is Godot's with Z turned round.
func at(values: Array) -> Vector3:
	return Vector3(values[0], values[1], -float(values[2]))


func frames(count: int) -> void:
	for frame in count:
		await get_tree().process_frame


func take(file: String) -> void:
	if screen:
		await RenderingServer.frame_post_draw
		get_viewport().get_texture().get_image().save_png(folder.path_join(file))
