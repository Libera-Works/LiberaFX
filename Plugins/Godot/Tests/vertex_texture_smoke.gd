extends "res://material_parameter_smoke.gd"
# #351 a movement in a texture, played by a material of the project on an Engine Model (docs/site/vertex-animation.md, "Textures that you have already"): a strip of
# 18 vertices and a texture of 18 x 8 texels, made here, on turned and smaller effects. The shader is the one of the guide, and shows (U, V, place in the movement)
# as its colour. Each pixel must be where the texture puts that point of the strip, for a particle that lives now: so the movement turns and shrinks with
# its particle. Each particle has its own place: its age / lifetime, and once more with its random number added. Helpers and camera: material_parameter_smoke.gd.
const COLUMNS := 9
const FRAMES := 8
const TURN := Vector3(20, 35, 15) # degrees
const SMALLER := 0.7
const MOVEMENT := "shader_type spatial;
render_mode unshaded, cull_disabled;
#include \"res://addons/liberafx/shaders/params/parameters.gdshaderinc\"
uniform sampler2D movement : filter_nearest;
uniform float frames = 8.0;
uniform float spread = 0.0;
varying flat float place;
void vertex() {
	vec4 time = LIBERA_PARAMETER(libera_ParticleTime); // age, age / lifetime, lifetime, random number
	place = fract(time.y + time.w * spread);
	float frame = place * frames;
	float first = floor(frame);
	vec3 a = textureLod(movement, vec2(UV2.x, (first + 0.5) / frames), 0.0).xyz;
	vec3 b = textureLod(movement, vec2(UV2.x, (mod(first + 1.0, frames) + 0.5) / frames), 0.0).xyz;
	VERTEX += mix(a, b, frame - first);
}
void fragment() { ALBEDO = vec3(UV, place); }
"


func cases() -> void:
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = MOVEMENT
	var image := Image.create(COLUMNS * 2, FRAMES, false, Image.FORMAT_RGBAF)
	for frame in FRAMES:
		for column in COLUMNS:
			var moved := offset(column, frame)
			for row in 2:
				image.set_pixel(column * 2 + row, frame, Color(moved.x, moved.y, moved.z))
	material.set_shader_parameter("movement", ImageTexture.create_from_image(image))
	for spread in [0.0, 1.0]:
		material.set_shader_parameter("spread", spread)
		await strip("cpu-model", material, spread, "")
		if compatibility:
			continue
		await strip("gpu-model", material, spread, "")
		hook("_test_set_cpu_sprites_on_gpu", false)
		await strip("cpu-model", material, spread, " (CPU instances)")
		hook("_test_set_cpu_sprites_on_gpu", true)


# Metres, in the model's space. The left edge rests.
func offset(column: int, frame: int) -> Vector3:
	var weight := column / (COLUMNS - 1.0)
	var turn := TAU * frame / FRAMES
	return Vector3(0.1 * cos(turn), 0.25 * sin(turn - TAU * weight), -0.3 * cos(turn - TAU * weight)) * weight


# The offset that the texture gives between its columns and frames.
func between(u: float, place: float) -> Vector3:
	var column := clampi(int(u * (COLUMNS - 1)), 0, COLUMNS - 2)
	var part := u * (COLUMNS - 1) - column
	var frame := int(place * FRAMES) % FRAMES
	var next := (frame + 1) % FRAMES
	return offset(column, frame).lerp(offset(column + 1, frame), part).lerp(offset(column, next).lerp(offset(column + 1, next), part), place * FRAMES - int(place * FRAMES))


# One metre long and 0.4 m high. UV2.x is the middle of the vertex's own column in the texture.
func resting() -> ArrayMesh:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	var points := PackedVector3Array()
	var uvs := PackedVector2Array()
	var columns := PackedVector2Array()
	var normals := PackedVector3Array()
	var triangles := PackedInt32Array()
	for column in COLUMNS:
		for row in 2:
			var u := column / (COLUMNS - 1.0)
			points.append(Vector3(u - 0.5, row * 0.4 - 0.2, 0))
			uvs.append(Vector2(u, row))
			columns.append(Vector2((column * 2 + row + 0.5) / (COLUMNS * 2), 0))
			normals.append(Vector3.BACK)
		if column > 0:
			var first := column * 2 - 2
			triangles.append_array([first, first + 1, first + 3, first, first + 3, first + 2])
	arrays[Mesh.ARRAY_VERTEX] = points
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_TEX_UV2] = columns
	arrays[Mesh.ARRAY_INDEX] = triangles
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


func strip(renderer: String, material: Material, spread: float, how: String) -> void:
	var what := renderer + how + (" with an own start" if spread > 0.0 else "")
	extra_meshes = {CUBE: resting()} # in place of the cube
	var players: Array = await start("parameters-" + renderer, material)
	extra_meshes = {}
	if players.is_empty():
		return
	var basis := Basis.from_euler(TURN * PI / 180.0).scaled(Vector3.ONE * SMALLER)
	for player in players:
		player.get_parent().basis = basis
	var image := await front(players, "movement_" + what.replace(" ", "_").replace("(", "").replace(")", ""))
	var up := Vector2(basis.y.x, basis.y.y) # the way of a particle in a second
	var drawn := 0
	var wrong := 0
	var first := ""
	var starts := {} # by effect and particle
	for y in image.get_height():
		for x in image.get_width():
			var pixel_color := image.get_pixel(x, y)
			if pixel_color.r + pixel_color.g + pixel_color.b < 0.05:
				continue
			drawn += 1
			var shown := Vector3(pixel_color.r, pixel_color.g, pixel_color.b) if compatibility else linear(pixel_color) # its unshaded colours arrive as they are
			var point := basis * (Vector3(shown.x - 0.5, shown.y * 0.4 - 0.2, 0) + between(minf(shown.x, 1.0), minf(shown.z, 0.9999)))
			var at := Vector2((x + 0.5) / 64.0 - 4.0, 7.0 - (y + 0.5) / 64.0)
			var found := false
			for index in PLACES.size():
				var way: Vector2 = at - Vector2(PLACES[index] + point.x, point.y)
				var age := way.dot(up) / up.length_squared()
				var second := roundi(age - 0.75)
				if second < 0 or second > 1 or absf(age - 0.75 - second) > 0.06 or (way - up * age).length() > 0.03:
					continue
				var start_place := fposmod(shown.z - (0.75 + second) / 4.0, 1.0)
				if spread == 0.0 and minf(start_place, 1.0 - start_place) > 0.02:
					continue
				starts["%d %d" % [index, second]] = start_place
				found = true
				break
			if not found:
				wrong += 1
				if first.is_empty():
					first = "%s at %s" % [shown, at]
	print("OBS %s: %d pixels, %d wrong %s, starts %s" % [what, drawn, wrong, first, starts])
	check(drawn > 4000, "%s: the strips draw (%d pixels)" % [what, drawn])
	check(wrong < drawn * 0.002, "%s: %d of %d pixels are not where the texture puts them, the first %s" % [what, wrong, drawn, first])
	check(starts.size() == 8, "%s: two particles of each effect (%d)" % [what, starts.size()])
	if spread > 0.0:
		var different := {}
		for value in starts.values():
			different[roundi(value * 50)] = true
		check(different.size() >= 2, "%s: the particles start at different places (%d)" % [what, different.size()])
	await finish(players)
