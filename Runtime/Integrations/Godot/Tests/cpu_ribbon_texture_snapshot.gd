extends SceneTree

# Test-hook only; capture returns a copy to this fixture, not a playback API.
func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	if OS.get_environment("LIBERAFX_CPU_RIBBON_ISOLATED") != "1":
		quit(77)
		return
	var effect := LibraCpuRibbonPrivateOffscreen.new()
	root.add_child(effect)
	var image := Image.create(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color(1, 0, 0, 1))
	var source := ImageTexture.create_from_image(image)
	var snapshot: Texture2D = effect._test_snapshot_image_texture(source)
	if snapshot == null:
		push_error("GPU texture snapshot was rejected.")
		quit(1)
		return
	image.fill(Color(0, 1, 0, 1))
	source.update(image)
	source = null
	var captured := snapshot.get_image()
	if captured == null:
		push_error("Snapshot readback failed.")
		quit(1)
		return
	var color := captured.get_pixel(0, 0)
	if color.r < 0.9 or color.g > 0.1:
		push_error("Snapshot changed with or lost its source.")
		quit(1)
		return
	var mip_image := Image.create(2, 2, true, Image.FORMAT_RGBA8)
	var mip_texture := ImageTexture.create_from_image(mip_image)
	if effect._test_snapshot_image_texture(mip_texture) != null:
		push_error("Mipped input was accepted.")
		quit(1)
		return
	effect.queue_free()
	quit(0)
