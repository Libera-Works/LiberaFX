extends RefCounted
## #279: saves an image a smoke read back as PNG, only in a full engine run. run-godot-smokes.py sets
## LIBERAFX_TEST_CAPTURE_DIR to captures/godot/<smoke>.<renderer> (from Select-Tests.py --run --include-engines) and leaves it
## unset for timed smokes; unset, save() returns the image at once and the smoke runs exactly as before.
## Use: load("res://liberafx_test_capture.gd").save(image, "name"); it returns the image, so it can wrap an expression.
## Files are <name>.png, the first image of a name, and <name>_last.png, overwritten by every later one (a polling loop
## keeps two images, the last being the one a failure saw). Float images are linear: they are written as sRGB.
## Alpha is dropped (opaque). A failed save is ignored: a capture never changes a smoke's result.

const _FLOAT_FORMATS := [Image.FORMAT_RF, Image.FORMAT_RGF, Image.FORMAT_RGBF, Image.FORMAT_RGBAF,
	Image.FORMAT_RH, Image.FORMAT_RGH, Image.FORMAT_RGBH, Image.FORMAT_RGBAH, Image.FORMAT_RGBE9995]


static func save(image: Image, name: String) -> Image:
	var folder := OS.get_environment("LIBERAFX_TEST_CAPTURE_DIR")
	if folder.is_empty() or image == null or image.is_empty():
		return image
	var copy := image.duplicate() as Image
	if copy.is_compressed() and copy.decompress() != OK:
		return image
	if _FLOAT_FORMATS.has(copy.get_format()):
		# Before the cut to 8 bits, and Image.linear_to_srgb works only after it: dark smoke would get bands.
		for y in copy.get_height():
			for x in copy.get_width():
				var colour := copy.get_pixel(x, y)
				if colour.r > 0.0 or colour.g > 0.0 or colour.b > 0.0:
					copy.set_pixel(x, y, colour.linear_to_srgb())
	copy.convert(Image.FORMAT_RGB8)
	DirAccess.make_dir_recursive_absolute(folder)
	var path := folder.path_join(name + ".png")
	if FileAccess.file_exists(path):
		path = folder.path_join(name + "_last.png")
	copy.save_png(path)
	return image
