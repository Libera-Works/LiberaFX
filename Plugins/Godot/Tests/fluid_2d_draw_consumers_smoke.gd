extends "res://fluid_2d_gpu_smoke.gd"


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	var first: Variant = load_player(viewport)
	var second: Variant = load_player(viewport)
	first.set_process_internal(false)
	second.set_process_internal(false)
	for mode: String in ["generated-ribbon", "generated-material", "generated-material-dye", "generated-material-fields", "generated-material-metaball"]:
		if mode.begins_with("generated-material"):
			var shader := Shader.new()
			var decode := "value.rgb / max(value.a, .000001)" if mode.ends_with("-dye") else "value.rgb"
			var alpha := "value.a"
			if mode.ends_with("-fields"):
				decode = "vec3(value.b)"
				alpha = "clamp(value.b, 0., 1.)"
			var coordinates := "UV" if mode == "generated-material" else "vec2(UV.x, 1.0 - UV.y)"
			if mode.ends_with("-metaball"):
				coordinates = "(SCREEN_UV - 0.5) * 4.0 + 0.5" # a metaball has no UV; the whole texture over the ball
			shader.code = "shader_type spatial; render_mode unshaded, cull_disabled; uniform sampler2D FluidTexture; void fragment() { vec4 value = texture(FluidTexture, " + coordinates + "); ALBEDO = " + decode + "; ALPHA = " + alpha + "; }"
			var material := ShaderMaterial.new()
			material.shader = shader
			var mesh := QuadMesh.new()
			mesh.size = Vector2(100, 100)
			for consumer in [first, second]:
				if not check(consumer.set_mesh_binding("/Game/LiberaTests/GeneratedMesh.GeneratedMesh", mesh) == 0 and consumer.set_material_binding("/Game/LiberaTests/GeneratedMaterial.GeneratedMaterial", material) == 0, "Explicit project material and mesh bindings"):
					return
		var package := FileAccess.get_file_as_bytes("res://" + mode + ".lfxp")
		if not check(first._play_package(package) == 0, mode + " compiled package loads: " + first.get_gpu_error()):
			return
		first.set_process_internal(false)
		for frame in range(30):
			if not check(first._advance(1.0 / 60.0) == 0, mode + " advances"):
				return
			await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
		var rendered: Dictionary = await capture(viewport, true)
		if not check(rendered.colored > 10 and rendered.translucent > 0, mode + " ordinary draw samples generated color: " + str(rendered)):
			return
		save_capture(viewport, "fluid-" + mode + ".png")
		if not check(second._play_package(package) == 0, "Independent draw consumer scope loads"):
			return
		second.set_process_internal(false)
		first.stop()
		var blank: Dictionary = await capture(viewport, true)
		if not check(blank.colored == 0, "Producer retirement invalidates the ordinary consumer; new sibling is still clear"):
			return
		for frame in range(30):
			if not check(second._advance(1.0 / 60.0) == 0, "Independent scope survives other producer retirement"):
				return
			await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
		var replay: Dictionary = await capture(viewport, true)
		if not check(replay.colored == rendered.colored, "Independent ordinary draw replays the same GPU state"):
			return
		second.stop()
		print("PASS ", mode, ": ", rendered, "; independent producer lifetime and replay")
	if await decal_without_fluid(viewport, first):
		quit(0)


# #428: a Godot decal cannot show a fluid's texture. The effect plays, and the decal draws with its material's own textures.
func decal_without_fluid(viewport: SubViewport, player: Variant) -> bool:
	var wall := MeshInstance3D.new()
	var quad := QuadMesh.new()
	quad.size = Vector2(100, 100)
	var black := StandardMaterial3D.new()
	black.albedo_color = Color.BLACK
	quad.material = black
	wall.mesh = quad
	viewport.add_child(wall)
	var image := Image.create(4, 4, false, Image.FORMAT_RGBA8)
	image.fill(Color.GREEN)
	var material := StandardMaterial3D.new()
	material.emission_enabled = true
	material.emission_texture = ImageTexture.create_from_image(image)
	if not check(player.set_material_binding("/Game/LiberaTests/GeneratedMaterial.GeneratedMaterial", material) == 0, "Decal material binding"):
		return false
	var before: Dictionary = await capture(viewport, true)
	var package := FileAccess.get_file_as_bytes("res://generated-material-decal.lfxp")
	if not check(player._play_package(package) == 0, "The decal's package loads: " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	for frame in range(30):
		if not check(player._advance(1.0 / 60.0) == 0, "The decal's effect advances"):
			return false
		await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
	var rendered: Dictionary = await capture(viewport, true)
	save_capture(viewport, "fluid-generated-material-decal.png")
	if not check(before.colored == 0 and rendered.colored > 1000, "The decal draws with its material's own texture: " + str(rendered)):
		return false
	player.stop()
	wall.queue_free()
	print("PASS generated-material-decal: ", rendered, "; without the fluid")
	return true
