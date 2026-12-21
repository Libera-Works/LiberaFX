extends SceneTree

# Post Process Screens (#112, docs/design/post-process.md) in Godot. post-process.lfxp (the Unreal
# Libera.Runtime.PostProcess fixture) has two Screens: a flash (exposure 1, flash red = time, distance
# falloff 5..15 m, screen falloff, priority 2) and an Override vignette .5 at priority 1. The effect sits
# 10 m in front of the camera (weight .5), so the merged block is exposure .5, flash red = time * .5 and
# vignette .5. LiberaPostProcessEffect is added to the camera automatically and applies the block with the
# shared composite shader.
# Fixture: CommentImageSmokeTests --post-process-fixtures <new dir>; copy post-process.lfxp next to this
# script. Needs a real RenderingDevice with an RGBA16F scene colour: run with --rendering-method forward_plus
# (not headless, not gl_compatibility).

const SIZE := Vector2i(256, 160)


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(DisplayServer.get_name() != "headless", "A real display backend is required"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://post-process.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.3, 0.3, 0.3)
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.fov = 60.0
	viewport.add_child(camera)
	camera.make_current()
	# Godot cameras look down -z: the effect is 10 m in front.
	var holder := Node3D.new()
	holder.position = Vector3(0, 0, -10)
	viewport.add_child(holder)

	var before := await sample(viewport)
	print("OBS: before centre ", before.centre, " corner ", before.corner)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.play_package(bytes) == 0, "Play"):
		return
	# 800 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 48:
		await process_frame
	if not check(has_effect(camera), "LiberaPostProcessEffect added to the camera's compositor"):
		return
	if not check(player.get_game_io_ports().any(func(port): return port["kind_name"] == "post_process"),
			"A post process port names its kind"):
		return
	var during := await sample(viewport)
	print("OBS: during centre ", during.centre, " corner ", during.corner, " effect time ", player.get_effect_time())
	if not check(luminance(during.centre) > luminance(before.centre) * 1.2, "Exposure and flash brighten the centre"):
		return
	if not check(during.centre.r - during.centre.g > 0.05, "The flash is red"):
		return
	var ratio_before := luminance(before.corner) / maxf(luminance(before.centre), 1e-4)
	var ratio_during := luminance(during.corner) / maxf(luminance(during.centre), 1e-4)
	if not check(ratio_during < ratio_before * 0.9, "The vignette darkens the corners"):
		return

	# Facing away, the flash fades off screen (screen falloff); the Override vignette still applies.
	camera.rotation = Vector3(0, PI, 0)
	for _frame in 4:
		await process_frame
	var away := await sample(viewport)
	print("OBS: facing away centre ", away.centre, " corner ", away.corner)
	if not check(absf(away.centre.r - away.centre.g) < 0.02, "No flash with the effect behind the camera"):
		return

	player.stop()
	camera.rotation = Vector3.ZERO
	for _frame in 4:
		await process_frame
	var after := await sample(viewport)
	print("OBS: after stop centre ", after.centre, " corner ", after.corner)
	if not check(after.centre.is_equal_approx(before.centre) and after.corner.is_equal_approx(before.corner),
			"Stopping the effect removes its Screens"):
		return
	print("PASS: Godot Post Process Screens (exposure, flash, vignette, screen falloff, stop)")
	quit(0)


func sample(viewport: SubViewport) -> Dictionary:
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	load("res://liberafx_test_capture.gd").save(image, "image")
	return {
		"centre": image.get_pixel(SIZE.x / 2, SIZE.y / 2),
		"corner": image.get_pixel(2, 2),
	}


func luminance(colour: Color) -> float:
	return colour.r * 0.2126 + colour.g * 0.7152 + colour.b * 0.0722


func has_effect(camera: Camera3D) -> bool:
	if camera.compositor == null:
		return false
	for effect in camera.compositor.compositor_effects:
		if effect != null and effect.get_class() == "LiberaPostProcessEffect":
			return true
	return false


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
