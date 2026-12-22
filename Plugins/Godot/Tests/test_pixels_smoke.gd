extends SceneTree

# liberafx_test_pixels.gd, which the picture checks of the smokes use, finds the same pixels as a plain loop over get_pixel:
# pictures with a plain background, equal rows and noise, in the formats a viewport gives (and a float one), at several steps.


func _initialize() -> void:
	var pixels: Variant = load("res://liberafx_test_pixels.gd")
	var random := RandomNumberGenerator.new()
	random.seed = 251
	var failures := 0
	var cases := 0
	for format in [Image.FORMAT_RGB8, Image.FORMAT_RGBA8, Image.FORMAT_RGBAH]:
		var image := Image.create_empty(61, 47, false, format)
		image.fill(Color(0.02, 0.03, 0.04))
		image.fill_rect(Rect2i(7, 5, 20, 21), Color(0.8, 0.5, 0.2, 0.5))
		image.fill_rect(Rect2i(30, 20, 31, 27), Color(0.1, 0.9, 0.3))
		for y in range(12, 18):
			for x in 61:
				image.set_pixel(x, y, Color(random.randf(), random.randf(), random.randf(), random.randf()))
		for step in [Vector2i.ONE, Vector2i(2, 2), Vector2i(1, 3), Vector2i(8, 1)]:
			for holds: Callable in [func(c: Color) -> bool: return c.get_luminance() > 0.1, func(c: Color) -> bool: return c.r > 0.5 and c.g < 0.6,
					func(c: Color) -> bool: return c.a < 0.6, func(_c: Color) -> bool: return true, func(_c: Color) -> bool: return false]:
				var expected := PackedInt32Array()
				for y in range(0, 47, step.y):
					for x in range(0, 61, step.x):
						if holds.call(image.get_pixel(x, y)):
							expected.append(y * 61 + x)
				cases += 1
				if pixels.where(image, holds, step) != expected:
					push_error("FAIL: format %d, step %s: not the pixels of the plain loop" % [format, step])
					failures += 1
	print("test_pixels_smoke: %d cases, %d wrong" % [cases, failures])
	quit(1 if failures > 0 or cases != 60 else 0)
