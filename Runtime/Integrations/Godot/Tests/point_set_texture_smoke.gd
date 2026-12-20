extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Morph colours (#102, docs/design/morph-colors.md), as Unreal's Libera.Runtime.PointSetTexture. point-set-texture.lfxp:
# CPU particles born on a 3 m plane whose Point Attributes read the Engine Texture "LogoTexture"; it is bound here to a
# 2 x 2 texture (rows top first: red, green / blue, white) and every particle must carry the texture's colour at its UV
# (u = x / 3 + 0.5, v = y / 3 + 0.5), bilinear between texel centres. gpu-point-set-texture.lfxp: the same on GPU
# particles. logo-morph.lfxp / gpu-logo-morph.lfxp (the CpuLogoMorph / GpuLogoMorph samples): after 3 s every particle
# is on logo B's disc with logo B's colours. gpu-point-set-morph.lfxp (the GpuPointSetMorph sample): its Emission bursts
# 4,096 and only the sphere's 325 particles live; after 3 s all have arrived (orange).
# Fixtures: CommentImageSmokeTests --morph-color-fixtures <dir>; copy the .lfxp and .node.txt files next to this script.
# Needs a real RenderingDevice (not headless).

const IDENTITY = "LogoTexture"
const TEXELS := [255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255]


func _initialize() -> void:
	run.call_deferred()


func expected(u: float, v: float) -> Color:
	var x := clampf(u * 2.0 - 0.5, 0.0, 1.0)
	var y := clampf(v * 2.0 - 0.5, 0.0, 1.0)
	var lanes := []
	for c in 4:
		var t00: float = TEXELS[c] / 255.0
		var t10: float = TEXELS[4 + c] / 255.0
		var t01: float = TEXELS[8 + c] / 255.0
		var t11: float = TEXELS[12 + c] / 255.0
		lanes.append((t00 * (1.0 - x) + t10 * x) * (1.0 - y) + (t01 * (1.0 - x) + t11 * x) * y)
	return Color(lanes[0], lanes[1], lanes[2], lanes[3])


func on_logo_b(p: Vector3, c: Color) -> bool:
	return Vector2(p.x, p.y).length() < 0.375 * 3.0 and absf(p.z) < 1e-3 and absf(c.r - 1.0) < 1e-3 \
		and c.g > 0.09 and c.g < 0.46 and c.b > 0.09 and c.b < 0.61 and c.a > -1e-3 and c.a < 1.001


func spawn(path: String, gpu: bool, bind: bool) -> Variant:
	var bytes := FileAccess.get_file_as_bytes(path)
	if not check(not bytes.is_empty(), "Fixture exists: " + path):
		return null
	if gpu:
		bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(player)
	if bind:
		var image := Image.create_from_data(2, 2, false, Image.FORMAT_RGBA8, PackedByteArray(TEXELS))
		if not check(player.set_texture_binding(IDENTITY, ImageTexture.create_from_image(image)) == 0, "Bind the texture"):
			return null
	if not check(player.play_package(bytes) == 0, "Play " + path + ": " + player.get_gpu_error()):
		return null
	return player


func read_gpu(player: Variant) -> Array:
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "GPU particle readback: " + str(read.get("error", ""))):
		return []
	var state: PackedFloat32Array = read["state"]
	var state_bytes := state.to_byte_array()
	var out := []
	for index in int(read["capacity"]):
		if not GpuParticles.alive(state_bytes, index):
			continue
		var gpu_color := GpuParticles.color(state_bytes, index)
		out.append([GpuParticles.position(state_bytes, index),
			Color(gpu_color.x, gpu_color.y, gpu_color.z, gpu_color.w)])
	return out


# `milliseconds` of 1/60 s frames (the runner's --fixed-fps 60).
func wait(milliseconds: int) -> void:
	for _frame in ceili(milliseconds * 60 / 1000.0):
		await process_frame


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()

	# Unbound: play refuses.
	var unbound: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	root.add_child(unbound)
	if not check(unbound.play_package(FileAccess.get_file_as_bytes("res://point-set-texture.lfxp")) != 0, "Play without the binding fails"):
		return
	unbound.queue_free()

	# CPU: every particle has the texture's colour at its place.
	var cpu: Variant = spawn("res://point-set-texture.lfxp", false, true)
	if cpu == null:
		return
	if not check(cpu.advance(0.0) == 0, "Advance"):
		return
	var values: PackedFloat64Array = cpu.call("_test_read_cpu_particles", FileAccess.get_file_as_string("res://point-set-texture.node.txt").strip_edges())
	var count := values.size() / 10
	var matching := 0
	for i in count:
		var want := expected(values[i * 10 + 1] / 3.0 + 0.5, values[i * 10 + 2] / 3.0 + 0.5)
		var error := maxf(maxf(absf(values[i * 10 + 4] - want.r), absf(values[i * 10 + 5] - want.g)),
			maxf(absf(values[i * 10 + 6] - want.b), absf(values[i * 10 + 7] - want.a)))
		if error < 1e-3:
			matching += 1
		if i == 0:
			print("OBS: CPU particle at ", values[i * 10 + 1], ", ", values[i * 10 + 2], ": ", values[i * 10 + 4], " ", values[i * 10 + 5],
				" ", values[i * 10 + 6], " ", values[i * 10 + 7], " (expected ", want, ")")
	print("OBS: CPU ", count, " particles, ", matching, " with the texture's colour")
	if not check(count == 256 and matching == count, "Every CPU particle has the texture's colour at its UV"):
		return
	cpu.stop()

	# CPU logo morph: after 3 s on logo B with its colours.
	var logo: Variant = spawn("res://logo-morph.lfxp", false, false)
	if logo == null:
		return
	for step in 181:
		if not check(logo.advance(1.0 / 60.0) == 0, "Advance the logo"):
			return
	values = logo.call("_test_read_cpu_particles", FileAccess.get_file_as_string("res://logo-morph.node.txt").strip_edges())
	count = values.size() / 10
	var on_logo := 0
	for i in count:
		if on_logo_b(Vector3(values[i * 10 + 1], values[i * 10 + 2], values[i * 10 + 3]),
				Color(values[i * 10 + 4], values[i * 10 + 5], values[i * 10 + 6], values[i * 10 + 7])):
			on_logo += 1
	print("OBS: CPU logo ", count, " particles, ", on_logo, " on logo B")
	if not check(count == 3000 and on_logo == count, "Every CPU particle arrived on logo B with its colours"):
		return
	logo.stop()

	# GPU: 64 particles with the texture's colour at their place.
	var gpu: Variant = spawn("res://gpu-point-set-texture.lfxp", true, true)
	if gpu == null:
		return
	await wait(500)
	var particles := read_gpu(gpu)
	var gpu_matching := 0
	for item in particles:
		var p: Vector3 = item[0]
		var c: Color = item[1]
		var want := expected(p.x / 3.0 + 0.5, p.y / 3.0 + 0.5)
		if maxf(maxf(absf(c.r - want.r), absf(c.g - want.g)), maxf(absf(c.b - want.b), absf(c.a - want.a))) < 2e-3:
			gpu_matching += 1
	print("OBS: GPU alive ", particles.size(), ", ", gpu_matching, " with the texture's colour")
	if not check(particles.size() == 64 and gpu_matching == 64, "Every GPU particle has the texture's colour at its UV"):
		return
	gpu.stop()

	# GPU logo morph: after 3 s on logo B with its colours.
	var gpu_logo: Variant = spawn("res://gpu-logo-morph.lfxp", true, false)
	if gpu_logo == null:
		return
	await wait(3600)
	particles = read_gpu(gpu_logo)
	var gpu_on_logo := 0
	for item in particles:
		if on_logo_b(item[0], item[1]):
			gpu_on_logo += 1
		elif gpu_on_logo == 0:
			print("OBS: GPU logo particle off logo B: ", item[0], " ", item[1])
	print("OBS: GPU logo alive ", particles.size(), ", ", gpu_on_logo, " on logo B")
	if not check(particles.size() == 64 and gpu_on_logo == 64, "Every GPU particle arrived on logo B with its colours"):
		return
	gpu_logo.stop()

	# GpuPointSetMorph: the Emission burst spawns; one particle per sphere point (325) lives and has arrived.
	var gpu_morph: Variant = spawn("res://gpu-point-set-morph.lfxp", true, false)
	if gpu_morph == null:
		return
	await wait(3600)
	particles = read_gpu(gpu_morph)
	var arrived := 0
	for item in particles:
		var c: Color = item[1]
		if absf(c.r - 1.0) < 1e-3 and absf(c.g - 0.55) < 1e-3 and absf(c.b - 0.15) < 1e-3:
			arrived += 1
	print("OBS: GPU morph alive ", particles.size(), ", ", arrived, " arrived")
	if not check(particles.size() == 325 and arrived == 325, "One GPU morph particle per sphere point arrived"):
		return
	gpu_morph.stop()
	print("PASS: Godot morph colours match Unreal")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
