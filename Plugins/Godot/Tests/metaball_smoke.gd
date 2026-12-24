extends SceneTree

# Metaball Renderer (docs/design/metaball-renderer.md) in Godot, CPU and GPU.
# CPU: the Marching Cubes ArrayMesh has triangles, every triangle is wound as a Godot front face seen
# from outside, the mesh stays in effect space (its local bounds hold the particles) and the instance
# transform is the coordinate basis once (a mirrored basis is used, so drawing the mesh mirrored or
# applying the basis twice fails).
# GPU: the metaball kernels build a non-empty surface: DrawArgs[0] > 0, the published count equals it
# (whole triangles, within the vertex budget), published vertices are finite and wound outward.
# GPU Engine Material: a ShaderMaterial whose shader includes libera_metaball.gdshaderinc and calls
# LIBERA_METABALL_VERTEX draws the surface with its own fragment (red here); one without the include
# cannot fetch the vertices, so the built-in surface draws instead (no red) and Godot warns.
# Fixtures: dotnet run --project Tests -- --metaball-fixture <dir>; copy cpu-metaball.lfxp,
# gpu-metaball.lfxp, gpu-metaball-engine.lfxp and direct-metaball.lfxp next to this script, and
# shaders/libera_metaball.gdshaderinc to METABALL_INCLUDE. Requires LIBERAFX_GODOT_TEST_HOOKS.

const POSITION := 0
const METABALL_INCLUDE := "res://addons/liberafx/shaders/libera_metaball.gdshaderinc"
const ENGINE_MATERIAL := "/Game/LiberaTests/M_MetaballSurface"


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
	camera.position = Vector3(0, 0, 3)
	camera.make_current()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	var world_env := WorldEnvironment.new()
	world_env.environment = environment
	root.add_child(world_env)
	var light := DirectionalLight3D.new()
	root.add_child(light)
	light.rotation_degrees = Vector3(-30, -25, 0)

	var cpu_bytes := FileAccess.get_file_as_bytes("res://cpu-metaball.lfxp")
	var gpu_bytes := FileAccess.get_file_as_bytes("res://gpu-metaball.lfxp")
	if not check(not cpu_bytes.is_empty() and not gpu_bytes.is_empty(), "Metaball fixtures exist"):
		return
	var cpu: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(cpu)
	# Effect Z maps to host -Z: a mirrored basis.
	if not check(cpu.set_coordinate_basis(1, 2, -3, 1.0) == 0, "Mirrored coordinate basis accepted"):
		return
	if not check(cpu._play_package(cpu_bytes) == 0, "Play cpu-metaball"):
		return
	var gpu: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(gpu)
	if not check(gpu._play_package(gpu_bytes) == 0, "Play gpu-metaball: " + gpu.get_gpu_error()):
		return
	for frame in 60:
		await process_frame

	# CPU surface.
	var stats: Dictionary = cpu.get_render_stats()
	var metaballs: Array = stats.get("cpu_metaballs", [])
	if not check(metaballs.size() == 1, "One CPU metaball surface: " + str(metaballs.size())):
		return
	var surface: Dictionary = metaballs[0]
	print("OBS: CPU metaball ", surface)
	if not check(surface["vertices"] > 0 and surface["triangles"] > 0, "The CPU metaball mesh has triangles"):
		return
	if not check(surface["outward_triangles"] == surface["triangles"],
			"Every CPU metaball triangle is a Godot front face seen from outside"):
		return
	if not check(surface["material"] == "ShaderMaterial", "The default CPU surface is the lit vertex-colour material"):
		return
	var particles: PackedFloat64Array = cpu.call("_test_read_cpu_particles", surface["system_node_id"])
	if not check(particles.size() >= 10, "The CPU system has particles"):
		return
	var aabb: AABB = surface["aabb"]
	var grown := aabb.grow(0.05)
	var transform: Transform3D = surface["transform"]
	for p in particles.size() / 10:
		var effect := Vector3(particles[p * 10 + 1], particles[p * 10 + 2], particles[p * 10 + 3])
		if not check(grown.has_point(effect), "The CPU mesh stays in effect space around particle " + str(effect) + " " + str(aabb)):
			return
		var host: PackedFloat64Array = cpu.convert_coordinates(PackedFloat64Array([effect.x, effect.y, effect.z]), POSITION, true)
		var drawn := transform * effect
		if not check(drawn.distance_to(Vector3(host[0], host[1], host[2])) < 1e-3,
				"The CPU instance draws effect space under the basis once: " + str(drawn) + " vs " + str(host)):
			return

	# GPU surface.
	var read: Dictionary = gpu.call("_test_read_gpu_metaball", 0)
	print("OBS: GPU metaball draw=", read.get("draw_vertices", -1), " published=", read.get("published", -1),
			" budget=", read.get("max_vertices", -1), " bounds=", read.get("bounds", []))
	if not check(read.get("result", -1) == 0, "GPU metaball readback: " + str(read.get("error", ""))):
		return
	var drawn_vertices: int = read["draw_vertices"]
	var published: int = read["published"]
	if not check(drawn_vertices > 0 and drawn_vertices % 3 == 0 and drawn_vertices <= read["max_vertices"],
			"The GPU metaball surface has whole triangles within its budget"):
		return
	if not check(published == drawn_vertices, "The published count is the clamped vertex count"):
		return
	var vertices: PackedFloat32Array = read["vertices"]
	for t in vertices.size() / 18:
		var corners: Array[Vector3] = []
		var normal := Vector3.ZERO
		for v in 3:
			var base := (t * 3 + v) * 6
			var position := Vector3(vertices[base], vertices[base + 1], vertices[base + 2])
			if not check(position.is_finite(), "Published GPU vertices are finite"):
				return
			corners.append(position)
			normal += Vector3(vertices[base + 3], vertices[base + 4], vertices[base + 5])
		if not check((corners[1] - corners[0]).cross(corners[2] - corners[0]).dot(normal) <= 1e-6,
				"Published GPU triangles are Godot front faces seen from outside"):
			return
	if not check(gpu.get_gpu_error() == "", "No GPU error: " + gpu.get_gpu_error()):
		return
	# Capture each renderer independently and ensure Stop removes its pixels.
	gpu.stop()
	if not await capture_surface("cpu", "res://cpu-metaball.lfxp", cpu):
		return
	if not check(gpu._play_package(gpu_bytes) == 0, "Restart GPU surface"):
		return
	if not await capture_surface("gpu", "res://gpu-metaball.lfxp", gpu):
		return
	var direct: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(direct)
	if not check(direct._play_package(FileAccess.get_file_as_bytes("res://direct-metaball.lfxp")) == 0, "Play Direct surface"):
		return
	# #492: a ball at rest is meshed once; the moving balls of the CPU sample are meshed again and again.
	for frame in 20:
		await process_frame
	var resting: Array = direct.get_render_stats().get("cpu_metaballs", [])
	if not check(resting.size() == 1 and resting[0]["triangles"] > 0 and resting[0]["builds"] == 1,
			"A metaball at rest is meshed once: " + str(resting)):
		return
	if not check(surface["builds"] > 5, "Moving balls are meshed each time: " + str(surface["builds"])):
		return
	if not await capture_surface("direct", "res://direct-metaball.lfxp", direct):
		return
	# #499: two renderers with the same balls have one surface; the second never builds, and both draw it.
	var pair: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(pair)
	if not check(pair._play_package(FileAccess.get_file_as_bytes("res://shared-metaball.lfxp")) == 0, "Play two renderers of one surface"):
		return
	for frame in 20:
		await process_frame
	var both: Array = pair.get_render_stats().get("cpu_metaballs", [])
	if not check(both.size() == 2 and both[0]["triangles"] > 0 and both[1]["triangles"] == both[0]["triangles"]
			and both[1]["aabb"] == both[0]["aabb"], "Two renderers draw the same surface: " + str(both)):
		return
	if not check(both[0]["builds"] > 5 and both[1]["builds"] == 0,
			"One surface is meshed for both: " + str(both[0]["builds"]) + " and " + str(both[1]["builds"])):
		return
	if not await capture_surface("shared", "res://shared-metaball.lfxp", pair):
		return
	if not check(FileAccess.file_exists(METABALL_INCLUDE), "Stage shaders/libera_metaball.gdshaderinc at " + METABALL_INCLUDE):
		return
	if not await capture_engine_material(true):
		return
	if not await capture_engine_material(false):
		return
	print("PASS: Godot draws CPU, GPU and Direct metaball surfaces and GPU Engine Materials; Stop clears each")
	quit(0)


func capture_surface(label: String, _fixture: String, player: Variant) -> bool:
	for frame in 45:
		await process_frame
	await RenderingServer.frame_post_draw
	var picture := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(picture, "picture")
	picture.save_png("res://metaball-" + label + ".png")
	var count := coverage(picture)
	print("OBS: ", label, " coverage=", count)
	if not check(count > 50, label + " surface is visible"):
		return false
	player.stop()
	for frame in 5:
		await process_frame
	await RenderingServer.frame_post_draw
	return check(coverage(load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "root")) < 10, label + " Stop removes pixels")


# The GPU surface under an Engine Material. With the include its red fragment draws the surface;
# without it the built-in surface (vertex colour) draws instead.
func capture_engine_material(with_include: bool) -> bool:
	var label := "gpu-engine" if with_include else "gpu-engine-fallback"
	var shader := Shader.new()
	shader.code = "shader_type spatial;\nrender_mode unshaded, cull_disabled;\n" \
			+ ("#include \"" + METABALL_INCLUDE + "\"\nvoid vertex() { LIBERA_METABALL_VERTEX }\n" if with_include else "") \
			+ "void fragment() { ALBEDO = vec3(1.0, 0.0, 0.0); }\n"
	var material := ShaderMaterial.new()
	material.shader = shader
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not check(player.set_material_binding(ENGINE_MATERIAL, material) == 0, label + ": bind the Engine Material"):
		return false
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://gpu-metaball-engine.lfxp")) == 0,
			label + ": play " + player.get_gpu_error()):
		return false
	for frame in 60:
		await process_frame
	await RenderingServer.frame_post_draw
	var picture := root.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(picture, "picture")
	picture.save_png("res://metaball-" + label + ".png")
	var red := 0
	for y in picture.get_height():
		for x in picture.get_width():
			var color := picture.get_pixel(x, y)
			if color.r > 0.6 and color.g < 0.2 and color.b < 0.2:
				red += 1
	var count := coverage(picture)
	print("OBS: ", label, " coverage=", count, " red=", red)
	if not check(count > 50, label + " surface is visible"):
		return false
	if with_include:
		if not check(red > 50 and red * 2 > count, label + ": the Engine Material's fragment draws the surface"):
			return false
	elif not check(red == 0, label + ": a material without the include falls back to the built-in surface"):
		return false
	if not check(player.get_gpu_error() == "", label + ": no GPU error: " + player.get_gpu_error()):
		return false
	player.stop()
	for frame in 5:
		await process_frame
	await RenderingServer.frame_post_draw
	if not check(coverage(load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "root")) < 10, label + " Stop removes pixels"):
		return false
	player.queue_free()
	return true


func coverage(picture: Image) -> int:
	var count := 0
	for y in picture.get_height():
		for x in picture.get_width():
			var color := picture.get_pixel(x, y)
			if color.r + color.g + color.b > 0.12:
				count += 1
	return count


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		print("FAIL: " + message)
		quit(1)
	return condition
