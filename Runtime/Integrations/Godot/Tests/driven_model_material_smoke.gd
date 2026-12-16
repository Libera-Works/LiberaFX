extends SceneTree

# Material pin inputs driven by graph values update every frame (#122).
# GPU: a GPU Model Renderer draws the Cube with the Engine Material builtin:unlit-color whose vector
# parameter "Color" = (frac(Time), 0.25, 0.5, 1). The test reads "Color" from the GPU model MultiMesh's
# surface material at two effect times: G/B are 0.25/0.5, R follows frac(time) and changes between the
# times, and the bound material itself keeps its default (each scope gets its own copy).
# CPU: the authored lifecycle's PhasePresetRender (a Direct Draw model whose Engine Material Color follows
# the current phase: red, green, blue). The CPU model's material copy is not reachable from script, so the
# test renders the cube through a camera and checks the dominant pixel colour per phase.
# Fixtures (next to this script):
#   dotnet run --project Tests -- --driven-model-material-fixture <dir>/driven-gpu-model.lfxp
#   dotnet run --project Tests -- --authored-lifecycle <dir>   (PhasePresetRender.lfxp)
# Needs a RenderingDevice: run windowed (not --headless).

const DEFAULT_COLOR := Color(0.9, 0.9, 0.9, 1)
const SHADER := """shader_type spatial;
render_mode unshaded, cull_disabled;
uniform vec4 Color : source_color = vec4(0.9, 0.9, 0.9, 1.0);
void fragment() {
	ALBEDO = Color.rgb;
}
"""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 4)
	camera.make_current()
	if not await gpu_case():
		return
	if not await cpu_case():
		return
	print("DRIVEN_MODEL_MATERIAL_SMOKE_PASS")
	quit(0)


func gpu_case() -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://driven-gpu-model.lfxp")
	if not check(not bytes.is_empty(), "GPU driven material fixture exists"):
		return false
	var material := unlit_material()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new()) == 0 and
			player.set_material_binding("builtin:unlit-color", material) == 0, "Cube and unlit-color bind"):
		return false
	if not check(player.play_package(bytes) == 0, "Play the GPU model package: " + player.get_gpu_error()):
		return false
	player.set_process(false)
	var samples: Array = []
	for step in [0.3, 0.45]:
		if not check(player.advance(step) == 0, "GPU advance: " + player.get_gpu_error()):
			return false
		await process_frame
		var instances: Array = []
		find_multimeshes(player, instances)
		if not check(instances.size() == 1, "One GPU model MultiMesh (found %d)" % instances.size()):
			return false
		var surface: Variant = instances[0].multimesh.mesh.surface_get_material(0)
		if not check(surface is ShaderMaterial and surface != material,
				"The GPU model draws a per-scope copy of the bound material"):
			return false
		var color := as_color(surface.get_shader_parameter("Color"))
		var time: float = player.get_effect_time().get("effect_time", -1.0)
		print("OBS: GPU effect time %.4f Color %s" % [time, color])
		if not check(color != DEFAULT_COLOR and absf(color.g - 0.25) < 1e-4 and absf(color.b - 0.5) < 1e-4 and
				absf(color.a - 1) < 1e-4, "GPU Color is driven, G/B = 0.25/0.5: %s" % color):
			return false
		if not check(absf(color.r - fposmod(time, 1.0)) < 1e-3, "GPU Color R = frac(time %.4f): %s" % [time, color]):
			return false
		samples.append(color.r)
	if not check(absf(samples[1] - samples[0]) > 0.1, "GPU Color R changes between times: %s" % [samples]):
		return false
	if not check(as_color(material.get_shader_parameter("Color")) == DEFAULT_COLOR,
			"The bound material keeps its default Color"):
		return false
	player.queue_free()
	await process_frame
	return true


func cpu_case() -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://PhasePresetRender.lfxp")
	if not check(not bytes.is_empty(), "CPU phase render fixture exists"):
		return false
	var viewport := SubViewport.new()
	viewport.size = Vector2i(128, 128)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.own_world_3d = true
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	var view_camera := Camera3D.new()
	view_camera.position = Vector3(0, 0, 3)
	view_camera.environment = environment
	viewport.add_child(view_camera)
	root.add_child(viewport)
	view_camera.make_current()
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	viewport.add_child(player)
	if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", BoxMesh.new()) == 0 and
			player.set_material_binding("builtin:unlit-color", unlit_material()) == 0, "CPU Cube and unlit-color bind"):
		return false
	if not check(player.play_package(bytes) == 0, "Play the CPU phase render package"):
		return false
	player.set_process(false)
	# Phase 0 (red) until 1 s, phase 1 (green) from 1.5 s, phase 2 (blue) from 4.5 s.
	var elapsed := 0.0
	for sample in [[0.5, 0], [2.0, 1], [5.0, 2]]:
		while elapsed < sample[0] - 1e-6:
			var step := minf(0.1, sample[0] - elapsed)
			if not check(player.advance(step) == 0, "CPU advance"):
				return false
			elapsed += step
		await RenderingServer.frame_post_draw
		await RenderingServer.frame_post_draw
		var counts := count_pixels(load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport"))
		print("OBS: CPU time %.2f phase %d red/green/blue pixels %s" % [sample[0], sample[1], counts])
		var phase: int = sample[1]
		if not check(counts[phase] > 32 and counts[(phase + 1) % 3] == 0 and counts[(phase + 2) % 3] == 0,
				"CPU phase %d draws its colour: %s" % [phase, counts]):
			return false
	viewport.queue_free()
	await process_frame
	return true


func unlit_material() -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = SHADER
	material.set_shader_parameter("Color", DEFAULT_COLOR)
	return material


func count_pixels(image: Image) -> Array:
	var counts := [0, 0, 0]
	for y in image.get_height():
		for x in image.get_width():
			var pixel := image.get_pixel(x, y)
			if pixel.r > 0.5 and pixel.g < 0.125 and pixel.b < 0.125:
				counts[0] += 1
			elif pixel.g > 0.5 and pixel.r < 0.125 and pixel.b < 0.125:
				counts[1] += 1
			elif pixel.b > 0.5 and pixel.r < 0.125 and pixel.g < 0.125:
				counts[2] += 1
	return counts


func as_color(value: Variant) -> Color:
	if value is Color:
		return value
	if value is Vector4:
		return Color(value.x, value.y, value.z, value.w)
	return Color(-1, -1, -1, -1)


func find_multimeshes(node: Node, out: Array) -> void:
	for child in node.get_children():
		if child is MultiMeshInstance3D and child.multimesh and child.multimesh.mesh is BoxMesh:
			out.append(child)
		find_multimeshes(child, out)


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("DRIVEN_MODEL_MATERIAL_SMOKE_FAIL: " + message)
		quit(1)
	return condition
