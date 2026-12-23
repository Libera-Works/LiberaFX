extends SceneTree

# The import makes the pictures of Procedural Textures on the CPU when there is no RenderingDevice (the Compatibility
# renderer). Here both ways draw every texture of the bundled samples that does not change, and the texels must agree:
# the same shader text ran, so what differs is the rounding of the two processors. The import writes both through one .exr
# writer with the same options, so mip levels and colour space cannot differ either; texture_assets_smoke imports them.
# Args: folders of packages (LiberaFx.Tests --particle-sample-fixtures, CommentImageSmokeTests --procedural-fixtures).

const CLOSE := 0.001 # one step of a half float from 1 to 2

var failures := 0
var seen := {}
var time := 0 # microseconds
var longest := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	for folder in OS.get_cmdline_user_args():
		for file in DirAccess.get_files_at(folder):
			if file.ends_with(".lfxp"):
				pictures(file, FileAccess.get_file_as_bytes(folder.path_join(file)))
	check(seen.size() >= 10, "%d different pictures" % seen.size())
	print("CPU: %.1f ms a picture, %.1f ms the longest" % [time / 1000.0 / maxi(seen.size(), 1), longest / 1000.0])
	if failures == 0:
		print("PASS: the CPU draws the pictures that the GPU draws")
	quit(0 if failures == 0 else 1)


# Many samples share a picture: each is compared once.
func pictures(file: String, bytes: PackedByteArray) -> void:
	for texture: Dictionary in ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes):
		if seen.has(texture["content"]):
			continue
		seen[texture["content"]] = true
		var gpu: Image = ClassDB.class_call_static("LiberaTextureAssets", "bake", bytes, texture["node"])
		var start := Time.get_ticks_usec()
		var cpu: Image = ClassDB.class_call_static("LiberaTextureAssets", "_bake_on_cpu", bytes, texture["node"])
		var spent := Time.get_ticks_usec() - start
		time += spent
		longest = maxi(longest, spent)
		compare("%s %s (%d)" % [file, texture["name"], texture["size"]], gpu, cpu)


func compare(what: String, gpu: Image, cpu: Image) -> void:
	if not check(gpu != null and cpu != null and not cpu.is_empty(), what + ": both drew it"):
		return
	check(gpu.get_size() == cpu.get_size() and gpu.get_format() == cpu.get_format() and gpu.has_mipmaps() == cpu.has_mipmaps(),
		"%s: one form: %s %s %s, %s %s %s" % [what, gpu.get_size(), gpu.get_format(), gpu.has_mipmaps(), cpu.get_size(), cpu.get_format(), cpu.has_mipmaps()])
	gpu.convert(Image.FORMAT_RGBAF)
	cpu.convert(Image.FORMAT_RGBAF)
	var a := gpu.get_data().to_float32_array()
	var b := cpu.get_data().to_float32_array()
	var worst := 0.0
	var sum := 0.0
	var apart := 0
	for at in a.size():
		var difference := absf(a[at] - b[at]) / maxf(1.0, absf(a[at]))
		if not difference <= CLOSE: # also when it is no number
			apart += 1
		worst = maxf(worst, difference)
		sum += difference
	check(apart == 0, "%s: %d of %d values apart, largest %f, mean %f" % [what, apart, a.size(), worst, sum / a.size()])


func check(condition: bool, label: String) -> bool:
	print(("ok   " if condition else "FAIL ") + label)
	if not condition:
		failures += 1
		push_error(label)
	return condition
