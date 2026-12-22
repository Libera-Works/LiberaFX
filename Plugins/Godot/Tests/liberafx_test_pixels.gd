extends RefCounted
## Finds the pixels of a read-back image for which a condition holds. A loop over get_pixel costs most of a smoke's time when it
## looks at many pictures; here the condition is asked once for each different colour, and a row that equals the one above it is
## not looked at again. The result is that of the plain loop (test_pixels_smoke.gd).
## Use: load("res://liberafx_test_pixels.gd").where(image, func(color: Color) -> bool: return color.r > 0.5, Vector2i(2, 2))


## The pixels, as y * width + x in reading order, of every step.x-th column and step.y-th row. The condition gets the colour
## that get_pixel gives, and must depend on nothing else.
static func where(image: Image, holds: Callable, step := Vector2i.ONE) -> PackedInt32Array:
	var found := PackedInt32Array()
	var width := image.get_width()
	var bytes := image.get_format() == Image.FORMAT_RGB8 or image.get_format() == Image.FORMAT_RGBA8
	var words := PackedInt32Array()
	if bytes: # one number per pixel; without mipmaps, and RGB8 to RGBA8 keeps every value
		var copy := image.duplicate() as Image
		copy.clear_mipmaps()
		copy.convert(Image.FORMAT_RGBA8)
		words = copy.get_data().to_int32_array()
	var known := {}
	var above := PackedInt32Array()
	var columns := PackedInt32Array() # of the row above, where it holds
	for y in range(0, image.get_height(), step.y):
		if not bytes:
			for x in range(0, width, step.x):
				if holds.call(image.get_pixel(x, y)):
					found.append(y * width + x)
			continue
		var row := words.slice(y * width, (y + 1) * width)
		if row != above:
			above = row
			columns.clear()
			for x in range(0, width, step.x):
				var word := row[x]
				var answer: Variant = known.get(word)
				if answer == null:
					answer = holds.call(image.get_pixel(x, y))
					known[word] = answer
				if answer:
					columns.append(x)
		for x in columns:
			found.append(y * width + x)
	return found
