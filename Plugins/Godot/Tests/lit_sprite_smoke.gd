extends SceneTree

# #344: the lit side of a sprite faces the viewer. CPU, GPU and Direct Draw sprites with a one-sided and a two-sided lit
# Engine Material stand beside a quad of the engine that faces the camera: with the light on the camera's side each is as
# bright as the quad, with the light behind nothing is lit. Fixtures: plain-{cpu,gpu,direct}-sprite.lfxp
# (Tests/MaterialParameterFixtures.cs).

const MATERIAL := "/Game/LiberaTests/M_Parameters"
const COLUMN := 1.3 # the quad, then each renderer one-sided and two-sided

var failures := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("LIT_SPRITE_SMOKE_FAIL: " + message)
		failures += 1
	return condition


func lit_material(sides: String) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = "shader_type spatial;\nrender_mode %s, diffuse_lambert, specular_disabled;\nvoid fragment() { ALBEDO = vec3(0.5); }" % sides
	return material


func place(index: int) -> Vector3:
	return Vector3((index - 3) * COLUMN, 0, 0)


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("LIT_SPRITE_SMOKE_FAIL: extension library not loaded")
			quit(1)
			return
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color.BLACK
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	root.add_child(world)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.keep_aspect = Camera3D.KEEP_WIDTH
	camera.size = COLUMN * 7
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var light := DirectionalLight3D.new()
	root.add_child(light)
	var materials := [lit_material("cull_back"), lit_material("cull_disabled")]
	var quad := MeshInstance3D.new()
	quad.mesh = QuadMesh.new()
	quad.material_override = materials[0]
	quad.position = place(0)
	root.add_child(quad)

	var compatibility := RenderingServer.get_rendering_device() == null
	var players: Array = []
	var names := ["the engine's quad"]
	for renderer: String in ["cpu", "gpu", "direct"]:
		for sides in 2:
			names.append("%s sprite, %s" % [renderer, ["one-sided", "two-sided"][sides]])
			if compatibility and renderer == "gpu":
				continue
			var player: Variant = ClassDB.instantiate("LiberaFxEffect")
			var holder := Node3D.new()
			holder.position = place(names.size() - 1)
			root.add_child(holder)
			holder.add_child(player)
			player.set_material_binding(MATERIAL, materials[sides])
			var bytes := FileAccess.get_file_as_bytes("res://plain-%s-sprite.lfxp" % renderer)
			if check(player._play_package(bytes) == 0, "%s plays: %s" % [renderer, player.get_gpu_error()]):
				player.set_process_internal(false)
				players.append(player)
	for frame in 150: # two particles in each column
		for player in players:
			player._advance_together([], 1.0 / 60.0)
		await process_frame
	for in_front in [true, false]:
		light.rotation_degrees = Vector3(-20, 30 if in_front else 150, 0)
		for frame in 3:
			await process_frame
		await RenderingServer.frame_post_draw
		var image: Image = load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "light_in_front" if in_front else "light_behind")
		var lit: Array[int] = [0, 0, 0, 0, 0, 0, 0]
		var low: Array[float] = [9, 9, 9, 9, 9, 9, 9]
		var high: Array[float] = [0, 0, 0, 0, 0, 0, 0]
		for y in range(0, image.get_height(), 2):
			for x in range(0, image.get_width(), 2):
				var value := image.get_pixel(x, y).g
				if value < 0.02:
					continue
				var at := mini(x * 7 / image.get_width(), 6)
				lit[at] += 1
				low[at] = minf(low[at], value)
				high[at] = maxf(high[at], value)
		for at in 7:
			if compatibility and names[at].begins_with("gpu"):
				continue
			print("OBS light %s, %s: %d pixels, %.3f to %.3f" % ["in front" if in_front else "behind", names[at], lit[at], low[at], high[at]])
			if in_front:
				check(lit[at] > 100 and low[0] > 0.1 and absf(low[at] - high[0]) < 0.02 and absf(high[at] - high[0]) < 0.02,
						"light in front: %s is as bright as the engine's quad" % names[at])
			else:
				check(lit[at] == 0, "light behind: %s has %d lit pixels" % [names[at], lit[at]])
	if failures == 0:
		print("LIT_SPRITE_SMOKE_PASS")
	quit(0 if failures == 0 else 1)
