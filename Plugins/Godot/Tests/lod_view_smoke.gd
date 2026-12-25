extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #146/#185 quality and LOD per view (docs/design/quality-lod.md §3.5) through a compiled package: quality-lod.lfxp of
# CommentImageSmokeTests --draw-order-fixtures <dir> (DrawOrderTests.QualityLod.cs) has three 1 m sprites: red "All"
# (every tier and distance), green "High" (Medium and up), blue "Near" (High and up, LOD band 0 = nearer than 20 m).
# One player, two SubViewports of one World3D whose cameras look at the owner from 5 m and 30 m:
#   - at tier High the near camera shows red, green and blue, the far one red and green but no blue;
#   - at tier Low both show red only;
#   - each camera keeps one bit of the reserved LOD layers (default 13..20) in its cull mask;
#   - #236: at Low green and blue are "off (quality/LOD)" and build nothing (their built count stands still);
#   - #249/#285 (quality-lod.md §8.2.9) quality-lod-fade.lfxp and quality-lod-fade-gpu.lfxp (RenderingDevice renderers), a
#     CPU and a GPU sprite whose Procedural Material reads LOD Fade (colour (1, -direction, 0)) and a 10 s LOD transition:
#     both cameras near see red; one moves to 30 m and fades it out (yellow) while the other still sees red; every frame
#     no pixel of the other group's colour (a copy that ignored culling showed to every camera);
#   - #254/#258 quality-lod-skip-cpu-trail.lfxp / quality-lod-skip-gpu-trail.lfxp (RenderingDevice renderers), red
#     Trail ribbons near-only with no transition: with both cameras at 30 m the ribbon is listed "off (quality/LOD)" and
#     its built count stands still (no strip / GPU mesh part); the first frame the near camera draws it again shows the
#     whole trail (at least half the red it showed before), so the Trail history kept running;
#   - #231 (RenderingDevice renderers): quality-stop-gpu.lfxp, a GPU Particle set to Stop and off on Low, has no particle
#     alive on Low, and the first frame back on High holds at most what one frame spawns.
#   - #391 (RenderingDevice renderers): quality-stop-fluid-{2d,3d}.lfxp, a fluid that is off on Low.
#   - #391: feature-levels-godot-{1,3}.lfxp, rows that are off at Feature Level 1 or 3.
# Needs a real window; LIBERAFX_PIXEL_ARTIFACTS keeps the captures.
const SIZE := Vector2i(320, 240)
const MIN_PIXELS := 20
const LOD_RANGE := 0xFF << 12 # layers 13..20 (libera_fx/lod/first_view_layer default)
var artifact_dir := ""
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func fail(message: String) -> void:
	push_error("FAIL: " + message)
	failures += 1


func set_tier(tier: int) -> void:
	ClassDB.class_call_static("LiberaFxQuality", "set_tier", tier)


func run() -> void:
	artifact_dir = OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	if DisplayServer.get_name() == "headless":
		push_error("FAIL: a real display backend is required")
		quit(1)
		return
	var package := FileAccess.get_file_as_bytes("res://quality-lod.lfxp")
	if package.is_empty():
		push_error("FAIL: compiler fixture res://quality-lod.lfxp is missing")
		quit(1)
		return

	var world := World3D.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	world.environment = environment
	var near_view := view_port(world)
	var far_view := view_port(world)
	var near_camera := camera_in(near_view, 5.0)
	var far_camera := camera_in(far_view, 30.0)

	var owner := Node3D.new()
	near_view.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("quality-lod.lfxp does not play")
	player.set_process_internal(false)

	for tier in [2, 0]:
		set_tier(tier)
		for i in range(4):
			player._advance(1.0 / 60.0)
			await process_frame
		await RenderingServer.frame_post_draw
		var near_bits: int = near_camera.cull_mask & LOD_RANGE
		var far_bits: int = far_camera.cull_mask & LOD_RANGE
		if near_bits == 0 or far_bits == 0 or near_bits == far_bits or (near_bits & (near_bits - 1)) != 0:
			fail("each camera must keep one LOD layer of its own (near %x far %x)" % [near_bits, far_bits])
		var near_image := near_view.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(near_image, "near_image")
		var far_image := far_view.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(far_image, "far_image")
		var near := count(near_image)
		var far := count(far_image)
		if tier == 2:
			if near.red <= MIN_PIXELS or near.green <= MIN_PIXELS or near.blue <= MIN_PIXELS:
				fail("High, 5 m: red, green and blue must draw: %s" % str(near))
			if far.red <= MIN_PIXELS or far.green <= MIN_PIXELS or far.blue != 0:
				fail("High, 30 m: red and green draw, blue does not: %s" % str(far))
		else:
			if near.red <= MIN_PIXELS or near.green != 0 or near.blue != 0:
				fail("Low, 5 m: only red draws: %s" % str(near))
			if far.red <= MIN_PIXELS or far.green != 0 or far.blue != 0:
				fail("Low, 30 m: only red draws: %s" % str(far))
		if tier == 0:
			# #236: the cards off at Low build nothing.
			var before := off_draws(player)
			for i in range(4):
				player._advance(1.0 / 60.0)
				await process_frame
			var after := off_draws(player)
			print("OBS: Low off cards ", after)
			if after.count < 2:
				fail("Low: green and blue are off (quality/LOD): %s" % str(after))
			if after.built != before.built:
				fail("Low: an off card builds nothing: built %d then %d" % [before.built, after.built])
		if not artifact_dir.is_empty():
			DirAccess.make_dir_recursive_absolute(artifact_dir)
			var name := "high" if tier == 2 else "low"
			near_image.save_png(artifact_dir.path_join("lod-view.%s.near.png" % name))
			far_image.save_png(artifact_dir.path_join("lod-view.%s.far.png" % name))
	# #146/#185 the editor's LOD distance preview: at 30 m the 5 m camera draws like the far one; cleared, blue is back.
	set_tier(2)
	for distance in [30.0, -1.0]:
		ClassDB.class_call_static("LiberaFxQuality", "set_lod_distance", distance)
		for i in range(4):
			player._advance(1.0 / 60.0)
			await process_frame
		await RenderingServer.frame_post_draw
		var image := near_view.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(image, "image")
		var seen := count(image)
		if distance > 0.0:
			if seen.red <= MIN_PIXELS or seen.green <= MIN_PIXELS or seen.blue != 0:
				fail("High, 5 m camera, LOD distance 30 m: red and green draw, blue does not: %s" % str(seen))
		elif seen.blue <= MIN_PIXELS:
			fail("High, 5 m camera, LOD distance cleared: blue draws again: %s" % str(seen))
		if not artifact_dir.is_empty():
			image.save_png(artifact_dir.path_join("lod-view.override%s.png" % ("30" if distance > 0.0 else "-auto")))
	player.stop()
	await fade_include(near_view)
	if RenderingServer.get_rendering_device() != null:
		# a Procedural Material needs a RenderingDevice
		await fade_per_view(near_view, far_view, far_camera, "quality-lod-fade.lfxp")
		await fade_per_view(near_view, far_view, far_camera, "quality-lod-fade-gpu.lfxp")
		await fade_per_view(near_view, far_view, far_camera, "quality-lod-fade-shape.lfxp") # #380 a material of Godot on LIBERA FX's own box
		for kind in ["cpu", "gpu", "direct"]: # #341; until two particles are joined
			await fade_per_view(near_view, far_view, far_camera, "quality-lod-fade-%s-ribbon.lfxp" % kind, 150)
		await skip_while_unseen(near_view, near_camera, far_camera, "quality-lod-skip-gpu-trail.lfxp", "gpuRibbon")
		# the CPU trail sample's glow texture is procedural (a RenderingDevice too)
		await skip_while_unseen(near_view, near_camera, far_camera, "quality-lod-skip-cpu-trail.lfxp", "cpuRibbon")
	if RenderingServer.get_rendering_device() != null:
		await gpu_stop(near_view)
		place(near_camera, 5.0)
		for kind in ["2d", "3d"]:
			await fluid_stop(near_view, "quality-stop-fluid-%s.lfxp" % kind)
	place(near_camera, 5.0)
	for level in [1, 3]:
		await feature_level(near_view, level)
	set_tier(-1)
	if failures == 0:
		print("PASS: Godot draws each card only in the cameras whose quality tier and LOD band include it")
		quit(0)
	else:
		push_error("FAIL: %d LOD view checks failed" % failures)
		quit(1)


func view_port(world: World3D) -> SubViewport:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = world
	viewport.own_world_3d = false
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	return viewport


# A camera on the owner's +Z side at distance metres; the vertical field of view covers ±2.2 m at the owner.
func camera_in(viewport: SubViewport, distance: float) -> Camera3D:
	var camera := Camera3D.new()
	camera.fov = rad_to_deg(2.0 * atan(2.2 / distance))
	camera.far = 100.0
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 0, distance), Vector3.ZERO)
	camera.make_current()
	return camera


# #249 per-view LOD Fade: each camera sees the sprite with its own LOD Fade.
func fade_per_view(near_view: SubViewport, far_view: SubViewport, far_camera: Camera3D, file: String, grow_frames := 0) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + file)
	if package.is_empty():
		fail("compiler fixture res://%s is missing" % file)
		return
	var holder := Node3D.new()
	near_view.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if file.contains("-shape"):
		var shader := Shader.new()
		shader.code = "shader_type spatial;\nrender_mode unshaded;\n#include \"res://addons/liberafx/shaders/params/lodfade.gdshaderinc\"\nvoid fragment() { ALBEDO = vec3(1.0, max(-LiberaLodFade().z, 0.0), 0.0); }"
		var material := ShaderMaterial.new()
		material.shader = shader
		player.set_material_binding("builtin:unlit-color", material)
	set_tier(2)
	place(far_camera, 6.0)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("%s does not play" % file)
		return
	player.set_process_internal(false)
	for i in range(grow_frames):
		player._advance(1.0 / 60.0)
		await process_frame
	for step in ["near", "fading"]:
		if step == "fading":
			place(far_camera, 30.0)
		# Every frame: a group's copy shown to the other group's camera (a copy that ignores culling also skips the
		# cameras' layer test) shows up as a few pixels of the other colour.
		for i in range(4):
			player._advance(1.0 / 60.0)
			await process_frame
			await RenderingServer.frame_post_draw
			var near_frame := count(near_view.get_texture().get_image())
			var far_frame := count(far_view.get_texture().get_image())
			if near_frame.yellow != 0 or (step == "fading" and i > 0 and far_frame.red != 0):
				fail("%s %s frame %d: a camera sees the other group's copy: near %s, other %s" % [file, step, i, str(near_frame), str(far_frame)])
		var near_image := near_view.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(near_image, "near_image")
		var far_image := far_view.get_texture().get_image()
		load("res://liberafx_test_capture.gd").save(far_image, "far_image")
		var near := count(near_image)
		var far := count(far_image)
		print("OBS: LOD Fade %s %s: near %s, other %s" % [file, step, str(near), str(far)])
		if near.red <= MIN_PIXELS or near.yellow != 0:
			fail("%s %s: the 5 m camera shows the sprite fully (red): %s" % [file, step, str(near)])
		if step == "near" and (far.red <= MIN_PIXELS or far.yellow != 0):
			fail("%s, both near: the other camera shows it fully too (red): %s" % [file, str(far)])
		if step == "fading" and (far.yellow <= MIN_PIXELS or far.red != 0):
			fail("%s: the 30 m camera inside the window fades it out (yellow): %s" % [file, str(far)])
		if not artifact_dir.is_empty():
			near_image.save_png(artifact_dir.path_join("lod-fade.%s.%s.near.png" % [file.get_basename(), step]))
			far_image.save_png(artifact_dir.path_join("lod-fade.%s.%s.other.png" % [file.get_basename(), step]))
	player.stop()
	holder.queue_free()
	place(far_camera, 30.0)


# #285 the include users' shaders read LOD Fade with: an unset instance is fully shown (red), one set as LIBERA sets a
# draw going out is yellow.
func fade_include(view: SubViewport) -> void:
	var shader := Shader.new()
	shader.code = """shader_type spatial;
render_mode unshaded;
#include "res://addons/liberafx/shaders/params/lodfade.gdshaderinc"
void fragment() { vec3 lod = LiberaLodFade(); ALBEDO = vec3(lod.x + lod.y, max(-lod.z, 0.0), 0.0); }
"""
	var material := ShaderMaterial.new()
	material.shader = shader
	var quad := MeshInstance3D.new()
	quad.mesh = QuadMesh.new()
	quad.material_override = material
	view.add_child(quad)
	for going_out in [false, true]:
		if going_out:
			quad.set_instance_shader_parameter("libera_lod_fade", Vector4(0.25, 0.75, -1.0, 0.0))
		for i in range(3):
			await process_frame
			await RenderingServer.frame_post_draw
		var seen := count(view.get_texture().get_image())
		print("OBS: lodfade.gdshaderinc %s: %s" % ["going out" if going_out else "unset", str(seen)])
		if (seen.yellow if going_out else seen.red) <= MIN_PIXELS or (seen.red if going_out else seen.yellow) != 0:
			fail("lodfade.gdshaderinc %s: %s" % ["going out" if going_out else "unset", str(seen)])
	quad.queue_free()


func place(camera: Camera3D, distance: float) -> void:
	camera.fov = rad_to_deg(2.0 * atan(2.2 / distance))
	camera.look_at_from_position(Vector3(0, 0, distance), Vector3.ZERO)


func count(image: Image) -> Dictionary:
	var counts := {"red": 0, "green": 0, "blue": 0, "yellow": 0}
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			var low_r := c.r < 0.25
			var low_g := c.g < 0.25
			var low_b := c.b < 0.25
			if c.r > 0.5 and c.g > 0.5 and low_b:
				counts.yellow += 1
			elif c.r > 0.5 and low_g and low_b:
				counts.red += 1
			elif low_r and c.g > 0.5 and low_b:
				counts.green += 1
			elif low_r and low_g and c.b > 0.5:
				counts.blue += 1
	return counts


# #254/#258: a Trail ribbon no camera draws builds no strip (GPU: no mesh part) but keeps its Trail history.
func skip_while_unseen(near_view: SubViewport, near_camera: Camera3D, far_camera: Camera3D, file: String, kind: String) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + file)
	if package.is_empty():
		fail("compiler fixture res://%s is missing" % file)
		return
	var holder := Node3D.new()
	near_view.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	set_tier(2)
	place(near_camera, 5.0)
	place(far_camera, 30.0)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("%s does not play" % file)
		return
	player.set_process_internal(false)
	for i in range(40):
		player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var reference: int = count(load("res://liberafx_test_capture.gd").save(near_view.get_texture().get_image(), "near_view")).red
	place(near_camera, 30.0)
	for i in range(4):
		player._advance(1.0 / 60.0)
		await process_frame
	var before := ribbon_entry(player, kind)
	for i in range(20):
		player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var after := ribbon_entry(player, kind)
	var hidden: int = count(load("res://liberafx_test_capture.gd").save(near_view.get_texture().get_image(), "near_view")).red
	place(near_camera, 5.0)
	var back := 0
	var frames := 0
	while frames < 8 and back <= MIN_PIXELS:
		player._advance(1.0 / 60.0)
		await process_frame
		await RenderingServer.frame_post_draw
		back = count(load("res://liberafx_test_capture.gd").save(near_view.get_texture().get_image(), "near_view")).red
		frames += 1
	print("OBS: skip %s: drawn red %d; unseen %s, built %d -> %d, red %d; first frame back (%d) red %d" % [file, reference,
		after.state, before.built, after.built, hidden, frames, back])
	if reference <= MIN_PIXELS:
		fail("%s: the near camera shows the ribbon (red %d)" % [file, reference])
	if after.state != "off (quality/LOD)" or after.built != before.built:
		fail("%s: no camera draws it: %s is off and builds nothing (%s, built %d -> %d)" % [file, kind, after.state, before.built, after.built])
	if hidden != 0:
		fail("%s: at 30 m nothing is drawn (red %d)" % [file, hidden])
	if back * 2 < reference:
		fail("%s: the first frame back shows the whole trail (red %d of %d)" % [file, back, reference])
	player.stop()
	holder.queue_free()
	place(far_camera, 30.0)


# The first visibility entry of kind (its state and built frames).
func ribbon_entry(player: Variant, kind: String) -> Dictionary:
	for draw in player.get_draw_visibility():
		if str(draw.get("kind", "")) == kind:
			return {"state": str(draw.get("state", "")), "built": int(draw.get("built", 0))}
	return {"state": "missing", "built": -1}


# #391 feature-levels-godot-{1,3}.lfxp: a row that is off at the renderer's Feature Level is not drawn and nothing is made for it.
# Red is always on; blue is off at level 3; green, and a GPU sprite whose Procedural Material (magenta) nothing else uses, at level 1.
func feature_level(view: SubViewport, level: int) -> void:
	var file := "feature-levels-godot-%d.lfxp" % level
	var package := FileAccess.get_file_as_bytes("res://" + file)
	if package.is_empty():
		fail("compiler fixture res://%s is missing" % file)
		return
	var holder := Node3D.new()
	view.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	set_tier(2)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("%s does not play: %s" % [file, player.get_gpu_error()])
		return
	player.set_process(false)
	for i in range(8):
		player._advance(1.0 / 60.0)
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(view.get_texture().get_image(), "feature_level_%d" % level)
	var seen := count(image)
	var magenta := 0
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			var c := image.get_pixel(x, y)
			if c.r > 0.5 and c.g < 0.25 and c.b > 0.5:
				magenta += 1
	print("OBS: Feature Level %d: %s, magenta %d" % [level, str(seen), magenta])
	if seen.red <= MIN_PIXELS or (seen.green > MIN_PIXELS) != (level == 3) or (seen.blue > MIN_PIXELS) != (level == 1):
		fail("Feature Level %d: red and %s draw: %s" % [level, "green" if level == 3 else "blue", str(seen)])
	if (magenta > MIN_PIXELS) != (level == 3 and RenderingServer.get_rendering_device() != null):
		fail("Feature Level %d: the GPU sprite draws at level 3 only (magenta %d)" % [level, magenta])
	player.stop()
	holder.queue_free()


# #236: the cards listed "off (quality/LOD)" and their built frames.
func off_draws(player: Variant) -> Dictionary:
	var result := {"count": 0, "built": 0}
	for draw in player.get_draw_visibility():
		if str(draw.get("state", "")) == "off (quality/LOD)":
			result.count += 1
			result.built += int(draw.get("built", 0))
	return result


# #231 a GPU Particle set to Stop and off on Low: alive particles on High, none on Low, few on the first frame back.
func gpu_stop(parent: Node) -> void:
	var package := FileAccess.get_file_as_bytes("res://quality-stop-gpu.lfxp")
	if package.is_empty():
		fail("compiler fixture res://quality-stop-gpu.lfxp is missing")
		return
	var holder := Node3D.new()
	parent.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	set_tier(2)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("quality-stop-gpu.lfxp does not play: " + player.get_gpu_error())
		return
	player.set_process_internal(false)
	var counts := []
	for tier in [2, 0, 2]:
		set_tier(tier)
		var frames := 60 if counts.is_empty() else (5 if tier == 0 else 1)
		for i in range(frames):
			player._advance(1.0 / 60.0)
			await process_frame
		counts.append(alive(player))
	print("OBS: GPU Stop alive High %d, Low %d, first frame back %d" % counts)
	if counts[0] <= 0:
		fail("High: the GPU system runs: %s" % str(counts))
	if counts[1] != 0:
		fail("Low: a stopped GPU system has no particles: %s" % str(counts))
	if counts[2] < 0 or counts[2] >= counts[0] / 4 + 1:
		fail("Back on High it resumes empty, without a catch-up: %s" % str(counts))
	player.stop()
	holder.queue_free()


# #391 a fluid that is off on Low: fire on High, none on Low, and less on the first frames back than before, for it began anew.
func fluid_stop(view: SubViewport, file: String) -> void:
	var package := FileAccess.get_file_as_bytes("res://" + file)
	if package.is_empty():
		fail("compiler fixture res://%s is missing" % file)
		return
	var holder := Node3D.new()
	view.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	set_tier(2)
	if player._play_package(package) != 0 or not player.is_playing():
		fail("%s does not play: %s" % [file, player.get_gpu_error()])
		return
	player.set_process_internal(false)
	var lit := []
	for step in [[2, 60], [0, 5], [2, 3], [2, 57]]:
		set_tier(step[0])
		for i in range(step[1]):
			player._advance(1.0 / 60.0)
			await process_frame
		await RenderingServer.frame_post_draw
		var image: Image = load("res://liberafx_test_capture.gd").save(view.get_texture().get_image(), "%s_%d" % [file.get_basename(), lit.size()])
		var pixels := 0
		for y in range(0, image.get_height(), 2):
			for x in range(0, image.get_width(), 2):
				if image.get_pixel(x, y).r > 0.1:
					pixels += 1
		lit.append(pixels)
	print("OBS: %s lit High %d, Low %d, first frames back %d, later %d" % ([file] + lit))
	if lit[0] <= MIN_PIXELS or lit[1] != 0 or lit[2] * 4 >= lit[0] * 3 or lit[3] * 2 <= lit[0]:
		fail("%s: fire on High, none on Low, and back on High it begins anew: %s" % [file, str(lit)])
	player.stop()
	holder.queue_free()


func alive(player: Variant) -> int:
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if gpu.get("result", -1) != 0:
		fail("GPU particle readback: " + str(gpu.get("error", "")))
		return -1
	var bytes: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
	var count := 0
	for index in int(gpu["capacity"]):
		if GpuParticles.alive(bytes, index):
			count += 1
	return count
