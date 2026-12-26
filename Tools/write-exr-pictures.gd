extends SceneTree
# Writes Tests/Fixtures/VertexAnimation/PictureFloat.exr and PictureHalf.exr with the engine's own .exr writer (#351): the reader of the editor
# (Editor/Services/Files/Exr) is tested with files that no code of LIBERA FX has made. FinishedAnimationTests has the same numbers.
#     godot --headless --script Tools/write-exr-pictures.gd -- <folder>
func _init() -> void:
	var folder := OS.get_cmdline_user_args()[0]
	for half in [false, true]:
		var image := Image.create(37, 40, false, Image.FORMAT_RGBAH if half else Image.FORMAT_RGBAF)
		for y in 40:
			for x in 37:
				image.set_pixel(x, y, Color(x * 0.25 - 3.0, y * 1.5 + x, -float(x * y) / 8.0, 0.5))
		if image.save_exr(folder.path_join("PictureHalf.exr" if half else "PictureFloat.exr")) != OK:
			push_error("not written")
	quit()
