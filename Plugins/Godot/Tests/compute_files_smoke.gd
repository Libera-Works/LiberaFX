extends SceneTree

# #311: the driver's binaries of the compute shaders stay in user:// from one start of the game to the next. Counts, not
# times. Every step is a start of its own (this script again, with "-- child"), in a folder of this test
# (LIBERAFX_COMPUTE_FILES_FOLDER, read with LIBERAFX_GODOT_TEST_HOOKS only); the test project has the setting off, the
# children turn it on. Fixture: gpu-procedural-model.lfxp. Needs a RenderingDevice.

const SETTING := "libera_fx/runtime/keep_compute_shaders"
const MAGIC := "LFXCBIN\n"
const HASH := 64
const HEADER := 8 + 2 * HASH + 8

var failures := 0
var folder := ""


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var words := OS.get_cmdline_user_args()
	if words.has("child"):
		await child(not words.has("off"))
		return
	folder = ProjectSettings.globalize_path("user://compute_files_smoke_%d_%d" % [OS.get_process_id(), Time.get_ticks_usec()])
	OS.set_environment("LIBERAFX_COMPUTE_FILES_FOLDER", folder)

	var first := start("the first start")
	var programs := int(first.get("programs", 0))
	check(programs > 0 and int(first.files_written) == programs and int(first.files_read) == 0, "it writes every program: %s" % [first])
	check(files().size() == programs, "one file each, nothing unfinished: %s" % [files()])
	var again := start("the second start")
	check(int(again.files_read) == programs and int(again.programs) == programs and int(again.files_written) == 0
		and int(again.compiles) == int(first.compiles) - programs, "it compiles none of them: %s" % [again])
	check(again.picture == first.picture and int(again.lit) > 100, "and draws the same picture: %s lit" % [again.lit])

	# One flipped byte in a binary, one file cut short, one empty.
	var names := files()
	var bytes := read(names[0])
	bytes[bytes.size() - 1] ^= 0x40
	write(names[0], bytes)
	write(names[1], read(names[1]).slice(0, HEADER + 10))
	write(names[2], PackedByteArray())
	repaired("damaged files", programs, 3, 0)
	# A good file under another key's name.
	write(names[0], read(names[1]))
	repaired("the file of another key", programs, 1, 0)
	# Whole and with the right key, but nothing the device can take: compiled once, and replaced.
	write(names[0], packed(names[0].get_basename(), "not a shader".to_utf8_buffer()))
	repaired("a binary the device refuses", programs, 0, 1)

	# Files that no start used for longer than they are kept (2 seconds here) go when something is written. Others stay.
	write("0".repeat(HASH) + ".lfxbin", "old".to_utf8_buffer())
	write("left.1.tmp", "old".to_utf8_buffer())
	write("notes.txt", "not ours".to_utf8_buffer())
	OS.delay_msec(3000)
	remove(names[0])
	OS.set_environment("LIBERAFX_COMPUTE_FILES_KEEP_SECONDS", "2")
	var cleaning := start("old files")
	OS.set_environment("LIBERAFX_COMPUTE_FILES_KEEP_SECONDS", "")
	check(int(cleaning.files_removed) >= 2 and not files().has("0".repeat(HASH) + ".lfxbin") and not files().has("left.1.tmp")
		and files().has("notes.txt"), "what is old goes, what is not ours stays: %s, %s" % [cleaning, files()])
	remove("notes.txt")
	start("filling up again")
	check(files().size() == programs, "every program has its file again: %d" % files().size())

	# The setting off: neither read nor written.
	remove(names[0])
	var off := start("the setting off", ["off"])
	check(int(off.programs) == programs and int(off.files_read) == 0 and int(off.files_written) == 0
		and files().size() == programs - 1, "off: %s" % [off])

	# A folder that cannot be made: its parent is a file. The effect plays as without files, and nothing is reported.
	var kept := folder
	OS.set_environment("LIBERAFX_COMPUTE_FILES_FOLDER", folder.path_join(names[1]).path_join("below"))
	var refused := start("a folder that cannot be written")
	check(int(refused.programs) == programs and int(refused.files_written) == 0 and refused.picture == first.picture,
		"it plays: %s" % [refused])
	check(not str(refused.output).contains("ERROR"), "without an error: " + str(refused.output))
	folder = kept
	for name in files():
		remove(name)
	DirAccess.remove_absolute(folder)
	if failures == 0:
		print("PASS: Godot compute files: second start, damaged, another key, refused, old, off, not writable (%d programs)" % programs)
	quit(1 if failures > 0 else 0)


func repaired(what: String, programs: int, damaged: int, refused: int) -> void:
	var bad := damaged + refused
	var result := start(what)
	check(int(result.files_damaged) == damaged and int(result.files_refused) == refused and int(result.files_written) == bad
		and int(result.programs) == programs, "%s: only those are compiled, once: %s" % [what, result])
	check(int(result.lit) > 100, what + ": it draws")
	var next := start(what + ", the next start")
	check(int(next.files_read) == programs and int(next.files_written) == 0, "%s: the files are good again: %s" % [what, next])


# A start of the game: plays the effect and says what it counted.
func start(what: String, more: Array = []) -> Dictionary:
	var output := []
	var words := ["--path", ProjectSettings.globalize_path("res://"), "--rendering-method", RenderingServer.get_current_rendering_method(),
		"--rendering-driver", RenderingServer.get_current_rendering_driver_name(), "--fixed-fps", "60",
		"--script", "res://compute_files_smoke.gd", "--", "child"]
	var code: int = load("res://liberafx_test_child.gd").run(words + more, output)
	var text := "".join(output)
	for line in text.split("\n"):
		if line.begins_with("CHILD "):
			var result: Dictionary = JSON.parse_string(line.substr(6))
			result["output"] = text if text.contains("ERROR") else ""
			check(code == 0, "%s ends with 0: %d" % [what, code])
			return result
	check(false, "%s says what it counted: %d %s" % [what, code, text])
	quit(1)
	return {"programs": -1, "compiles": -1, "files_read": -1, "files_written": -1, "files_damaged": -1, "files_refused": -1,
		"files_removed": -1, "lit": 0, "picture": "", "output": text}


func child(on: bool) -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	ProjectSettings.set_setting(SETTING, on)
	RenderingServer.set_default_clear_color(Color.BLACK)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(effect)
	var played: int = effect._play_package(FileAccess.get_file_as_bytes("res://gpu-procedural-model.lfxp"))
	effect.set_process_internal(false)
	for frame in 60:
		played = maxi(played, effect._advance(1.0 / 60.0))
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(root.get_texture().get_image(), "root")
	var lit := 0
	for y in range(0, image.get_height(), 2):
		for x in range(0, image.get_width(), 2):
			if image.get_pixel(x, y).get_luminance() > 0.2:
				lit += 1
	var context := HashingContext.new()
	context.start(HashingContext.HASH_SHA256)
	context.update(image.get_data())
	var result: Dictionary = effect._test_shader_cache()
	result["lit"] = lit
	result["picture"] = context.finish().hex_encode()
	print("CHILD ", JSON.stringify(result))
	quit(0 if played == 0 else 1)


# As LiberaFxGodotComputeFiles.cpp lays a file out.
func packed(key: String, binary: PackedByteArray) -> PackedByteArray:
	var context := HashingContext.new()
	context.start(HashingContext.HASH_SHA256)
	context.update(binary)
	var out := (MAGIC + key + context.finish().hex_encode()).to_ascii_buffer()
	var length := PackedByteArray()
	length.resize(8)
	length.encode_u64(0, binary.size())
	return out + length + binary


func files() -> PackedStringArray:
	return DirAccess.get_files_at(folder)


func read(name: String) -> PackedByteArray:
	return FileAccess.get_file_as_bytes(folder.path_join(name))


func write(name: String, bytes: PackedByteArray) -> void:
	var file := FileAccess.open(folder.path_join(name), FileAccess.WRITE)
	file.store_buffer(bytes)
	file.close()


func remove(name: String) -> void:
	DirAccess.remove_absolute(folder.path_join(name))


func check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
	return condition
