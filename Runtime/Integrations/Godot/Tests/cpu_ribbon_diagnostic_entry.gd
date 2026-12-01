extends SceneTree

# Test-hook 4.7.0 stable only. Use a separate, visible LFRD 14/15 package.
func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	if OS.get_environment("LIBERAFX_CPU_RIBBON_ISOLATED") != "1":
		quit(77)
		return
	var path := OS.get_environment("LIBERAFX_CPU_RIBBON_DIAGNOSTIC_PACKAGE")
	var project := OS.get_environment("LIBERAFX_CPU_RIBBON_PROJECT_HEX").hex_decode()
	if path.is_empty() or project.size() != 16:
		quit(77)
		return
	var bytes := FileAccess.get_file_as_bytes(path)
	var player := LibraEffectPlayer.new()
	var anchor := Node3D.new()
	var camera := Camera3D.new()
	root.add_child(player)
	root.add_child(anchor)
	root.add_child(camera)
	camera.position = Vector3(0, 0, 5)
	camera.current = true
	if player.play_cpu_ribbon_color_diagnostic(bytes, project) != 0:
		push_error("Diagnostic entry start failed.")
		quit(1)
		return
	if player.advance_cpu_ribbon_color_diagnostic(0.0, anchor, camera) != 0 or player.pause() != 0:
		push_error("Diagnostic first frame or pause failed.")
		quit(1)
		return
	if not player.is_paused() or player.advance_cpu_ribbon_color_diagnostic(0.016, anchor, camera) == 0:
		push_error("Paused diagnostic advanced.")
		quit(1)
		return
	var pixels := PackedByteArray()
	for attempt in range(120):
		await process_frame
		pixels = player.cpu_ribbon_color_diagnostic_pixels()
		if not pixels.is_empty():
			break
	var visible := false
	for index in range(0, pixels.size(), 4):
		if pixels[index] > 4 or pixels[index + 1] > 4 or pixels[index + 2] > 4:
			visible = true
			break
	if not visible or player.resume() != 0 or player.advance_cpu_ribbon_color_diagnostic(0.016, anchor, camera) != 0:
		push_error("Diagnostic pixels, resume or second frame failed.")
		quit(1)
		return
	player.stop()
	if player.is_playing() or not player.cpu_ribbon_color_diagnostic_pixels().is_empty():
		push_error("Stopped diagnostic remained visible.")
		quit(1)
		return
	if player.play_cpu_ribbon_color_diagnostic(bytes, project) != 0:
		push_error("Diagnostic restart failed.")
		quit(1)
		return
	player.stop()
	player.queue_free()
	anchor.queue_free()
	camera.queue_free()
	quit(0)
