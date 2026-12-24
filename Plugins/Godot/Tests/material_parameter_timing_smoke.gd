extends SceneTree

# #300 material parameters, timing: 200 effects of one CPU template and 10 of one GPU template (Tests/
# MaterialParameterFixtures.cs; about four live particles each), stepped together at 1/60 s, without parameters (plain-*)
# and with them (parameters-*: a ShaderMaterial that reads three). Wall-clock ms per frame, vsync off. The milliseconds
# count only from a run under the measure lock; outside it the smoke checks only that every case plays. A build from before
# the parameters (no parameters.gdshaderinc) times the plain cases alone.
# Arguments after "--" narrow it: kinds=plain renderers=gpu-sprite,gpu-model gpu=10,100 seconds=3 frames=1500 rounds=3.
# Comparing two builds: the same kinds in both, and at least one second of warm-up, because the GPU's clock rises slowly.
const MATERIAL := "/Game/LiberaTests/M_Parameters"
const CUBE := "/Engine/BasicShapes/Cube.Cube"
const WARMUP := 240
const PLAIN := "shader_type spatial;
render_mode unshaded, cull_disabled;
void fragment() { ALBEDO = vec3(0.2, 0.4, 0.8); }
"
const READS := "shader_type spatial;
render_mode unshaded, cull_disabled;
#include \"res://liberafx/params/studio.gdshaderinc\"
varying flat vec3 shown;
void vertex() {
	shown = LIBERA_PARAMETER(studio_Glow).rgb + LIBERA_PARAMETER(studio_Rim).rgb * 0.1 + LIBERA_PARAMETER(studio_Heat).rgb * 0.1;
}
void fragment() { ALBEDO = shown; }
"

var failures := 0
var options := {"kinds": "plain,parameters", "renderers": "cpu-sprite,cpu-model,gpu-sprite,gpu-model", "gpu": "10", "seconds": "0", "frames": "240", "rounds": "3"}


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func make_players(package: String, count: int) -> Array:
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % package)
	if not check(not bytes.is_empty(), "%s: fixture is missing" % package):
		return []
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = READS if package.begins_with("parameters") else PLAIN
	var cube := BoxMesh.new()
	var players: Array = []
	var side := int(ceil(sqrt(float(count))))
	for index in count:
		var holder := Node3D.new()
		holder.position = Vector3((index % side - side / 2.0) * 1.5, 0, -(index / side) * 1.5)
		root.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		player.set_mesh_binding(CUBE, cube)
		player.set_material_binding(MATERIAL, material)
		if not check(player._play_package(bytes) == 0, "%s plays: %s" % [package, player.get_gpu_error()]):
			return []
		player.set_process_internal(false) # only advance_together steps
		players.append(player)
	return players


# Mean wall-clock ms per frame and ms in advance_together.
func measure(players: Array, frames: int) -> Vector2:
	var others: Array = players.slice(1)
	var advance := 0
	var start := Time.get_ticks_usec()
	for frame in frames:
		var before := Time.get_ticks_usec()
		players[0]._advance_together(others, 1.0 / 60.0)
		advance += Time.get_ticks_usec() - before
		await process_frame
	return Vector2(Time.get_ticks_usec() - start, advance) / 1000.0 / frames


func time_case(kind: String, renderer: String, count: int) -> bool:
	var players := make_players(kind + "-" + renderer, count)
	if players.is_empty():
		return false
	var started := Time.get_ticks_msec()
	await measure(players, WARMUP)
	while Time.get_ticks_msec() - started < float(options.seconds) * 1000.0:
		await measure(players, 60)
	var rounds := PackedStringArray()
	var sum := Vector2.ZERO
	for round in int(options.rounds):
		var result := await measure(players, int(options.frames))
		sum += result / int(options.rounds)
		rounds.append("%.3f" % result.x)
	print("material_parameter_timing: %s-%s x %d: frame ms %.3f (rounds %s); advance_together ms %.3f" %
		[kind, renderer, count, sum.x, " ".join(rounds), sum.y])
	for player in players:
		player.stop()
		player.get_parent().queue_free()
	for frame in 8:
		await process_frame
	return true


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	for argument in OS.get_cmdline_user_args():
		var pair := argument.split("=")
		if check(pair.size() == 2 and options.has(pair[0]), "unknown argument " + argument):
			options[pair[0]] = pair[1]
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 12, 18), Vector3(0, 0, -8))
	camera.make_current()
	var kinds: PackedStringArray = options.kinds.split(",")
	if not FileAccess.file_exists("res://addons/liberafx/shaders/params/parameters.gdshaderinc"):
		kinds = PackedStringArray(["plain"])
	for renderer: String in options.renderers.split(","):
		for count: String in (options.gpu if renderer.begins_with("gpu") else "200").split(","):
			for kind in kinds:
				if not await time_case(kind, renderer, int(count)):
					quit(1)
					return
	if failures == 0:
		print("PASS: material parameter timing")
	quit(0 if failures == 0 else 1)
