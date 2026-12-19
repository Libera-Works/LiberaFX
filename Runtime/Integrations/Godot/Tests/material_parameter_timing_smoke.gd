extends SceneTree

# #300 material parameters, timing: 200 effects of one CPU template and 10 of one GPU template (Tests/
# MaterialParameterFixtures.cs; about four live particles each), stepped together at 1/60 s, without parameters (plain-*)
# and with them (parameters-*: a ShaderMaterial that reads three). Wall-clock ms per frame, vsync off. The milliseconds
# count only from a run under the measure lock; outside it the smoke checks only that every case plays. A build from before
# the parameters (no parameters.gdshaderinc) times the plain cases alone.
const MATERIAL := "/Game/LiberaTests/M_Parameters"
const CUBE := "/Engine/BasicShapes/Cube.Cube"
const WARMUP := 240
const FRAMES := 240
const ROUNDS := 3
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
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		holder.add_child(player)
		player.set_mesh_binding(CUBE, cube)
		player.set_material_binding(MATERIAL, material)
		if not check(player.play_package(bytes) == 0, "%s plays: %s" % [package, player.get_gpu_error()]):
			return []
		player.set_process(false) # only advance_together steps
		players.append(player)
	return players


# Mean wall-clock ms per frame and ms in advance_together.
func measure(players: Array, frames: int) -> Vector2:
	var others: Array = players.slice(1)
	var advance := 0
	var start := Time.get_ticks_usec()
	for frame in frames:
		var before := Time.get_ticks_usec()
		players[0].advance_together(others, 1.0 / 60.0)
		advance += Time.get_ticks_usec() - before
		await process_frame
	return Vector2(Time.get_ticks_usec() - start, advance) / 1000.0 / frames


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 12, 18), Vector3(0, 0, -8))
	camera.make_current()
	var kinds := ["plain"]
	if FileAccess.file_exists("res://addons/liberafx/shaders/params/parameters.gdshaderinc"):
		kinds.append("parameters")
	for renderer in ["cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model"]:
		var count := 10 if renderer.begins_with("gpu") else 200
		for kind: String in kinds:
			var players := make_players(kind + "-" + renderer, count)
			if players.is_empty():
				quit(1)
				return
			await measure(players, WARMUP)
			var rounds := PackedStringArray()
			var sum := Vector2.ZERO
			for round in ROUNDS:
				var result := await measure(players, FRAMES)
				sum += result / ROUNDS
				rounds.append("%.3f" % result.x)
			print("material_parameter_timing: %s-%s x %d: frame ms %.3f (rounds %s); advance_together ms %.3f" %
				[kind, renderer, count, sum.x, " ".join(rounds), sum.y])
			for player in players:
				player.stop()
				player.get_parent().queue_free()
			for frame in 8:
				await process_frame
	if failures == 0:
		print("PASS: material parameter timing")
	quit(0 if failures == 0 else 1)
