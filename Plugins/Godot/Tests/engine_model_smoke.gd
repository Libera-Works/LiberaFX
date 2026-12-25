extends "res://material_parameter_smoke.gd"
# #380 a Procedural Material on an Engine Model (Tests/MaterialParameterFixtures.EngineModels.cs): a standing square of one metre with two surfaces and black
# vertex colours shows (U, V, 0.5), U = 0 at its left and V = 0 at its top as in the other engines, on the GPU chain and with CPU instances. The model's own
# material is not bound: the effect must not ask for it. Helpers and camera: material_parameter_smoke.gd.
const TWO_SLOTS := "/Game/LiberaTests/SM_TwoSlots"


func cases() -> void:
	for how in ["", " (CPU instances)"]:
		if not how.is_empty():
			if compatibility:
				break
			hook("_test_set_cpu_sprites_on_gpu", false)
		elif not compatibility: # GPU Particles need a RenderingDevice
			await square("engine-gpu-uv", how, true)
			await square("engine-gpu-uv", " without UVs", false)
			await particle_values("gpu-values", how, "engine-", two_slots(true, 0.4))
		await square("engine-cpu-uv", how, true)
		await square("engine-cpu-uv", " without UVs" + how, false)
		await square("engine-direct-uv", how, true)
		await particle_values("cpu-values", how, "engine-", two_slots(true, 0.4))
	if not compatibility:
		hook("_test_set_cpu_sprites_on_gpu", true)


# It faces the camera, which looks along -Z. Each half has its own four vertices and its own surface.
func two_slots(uvs: bool, size: float) -> ArrayMesh:
	var mesh := ArrayMesh.new()
	for half in 2:
		var arrays := []
		arrays.resize(Mesh.ARRAY_MAX)
		var left := half * 0.5
		arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(left - 0.5, -0.5, 0) * size, Vector3(left - 0.5, 0.5, 0) * size, Vector3(left, -0.5, 0) * size, Vector3(left, 0.5, 0) * size])
		arrays[Mesh.ARRAY_NORMAL] = PackedVector3Array([Vector3.BACK, Vector3.BACK, Vector3.BACK, Vector3.BACK])
		arrays[Mesh.ARRAY_COLOR] = PackedColorArray([Color.BLACK, Color.BLACK, Color.BLACK, Color.BLACK])
		if uvs:
			arrays[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2(left, 1), Vector2(left, 0), Vector2(left + 0.5, 1), Vector2(left + 0.5, 0)])
		arrays[Mesh.ARRAY_INDEX] = PackedInt32Array([0, 1, 3, 0, 3, 2])
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func square(package: String, how: String, uvs: bool) -> void:
	var what := package + how
	extra_meshes = {TWO_SLOTS: two_slots(uvs, 1.0)}
	var players: Array = await start(package, StandardMaterial3D.new())
	extra_meshes = {}
	if players.is_empty():
		return
	var image := await front(players, what.replace(" ", "_").replace("(", "").replace(")", ""))
	var direct := package.contains("direct")
	var drawn := 0
	var halves := 0
	var wrong := 0
	var first := ""
	var seen := {}
	for y in image.get_height():
		for x in image.get_width():
			var pixel_color := image.get_pixel(x, y)
			if pixel_color.r + pixel_color.g + pixel_color.b < 0.1:
				continue
			drawn += 1
			var u := fposmod((x + 0.5) / 64.0 - 0.5, 1.0) # the squares stand 2 m apart, at -3, -1, 1 and 3 m
			# Direct Draw: the middle at 0 m. The particles: at 0.75 and 1.75 m, on the GPU at 2.75 m too: its first is born at 0 s, not at 1 s.
			var v := fposmod((0.5 if direct else 1.25) - (7.0 - (y + 0.5) / 64.0), 1.0)
			if u >= 0.5:
				halves += 1
			if not uvs:
				seen[pixel_color.to_html()] = true
				continue
			var shown := linear(pixel_color)
			if v < 0.06 or v > 0.94 or (absf(shown.x - u) < 0.02 and absf(shown.y - v) < 0.05 and absf(shown.z - 0.5) < 0.01):
				continue
			wrong += 1
			if first.is_empty():
				first = "%s where (%.3f, %.3f, 0.5) belongs" % [shown, u, v]
	var whole := (4 if direct else 12 if package.contains("gpu") else 8) * 64 * 64
	print("OBS %s: %d pixels, %d of the right half, %d wrong %s %s" % [what, drawn, halves, wrong, first, seen.keys().slice(0, 4)])
	check(absf(drawn - whole) < whole * 0.05, "%s: the squares draw whole (%d pixels)" % [what, drawn])
	check(absf(halves * 2.0 - drawn) < drawn * 0.05, "%s: both surfaces draw (%d of %d)" % [what, halves, drawn])
	check(wrong == 0, "%s: %d wrong pixels, the first %s" % [what, wrong, first])
	if not uvs:
		check(seen.size() == 1, "%s: one colour without UVs (%d)" % [what, seen.size()])
	await finish(players)
