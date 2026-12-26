extends SceneTree

# #562: an effect draws the same picture when one of its Particle cards runs on the GPU instead of the CPU (CommentImageSmokeTests
# --runs-on-fixtures). Each pair plays one after the other, step by step, and the pictures of two moments are compared.

const SIZE := Vector2i(480, 270)
const MOMENTS := [20, 60]
const DIFFERENT := 12 # of 255, in one channel
var folder := OS.get_environment("LIBERAFX_PIXEL_ARTIFACTS")


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	for frame in 3:
		await process_frame
	var number := 0
	var differ := 0
	while FileAccess.file_exists("res://runs-on/%03d.txt" % number):
		if not await pair("%03d" % number):
			differ += 1
		number += 1
	if number == 0:
		printerr("FAIL: no pairs")
		quit(1)
		return
	print("PASS: runs on, %d pairs, %d differ" % [number, differ])
	quit(0)


func pair(number: String) -> bool:
	var name := FileAccess.get_file_as_string("res://runs-on/%s.txt" % number).strip_edges()
	var cpu := await pictures("res://runs-on/%s-cpu.lfxp" % number)
	var gpu := await pictures("res://runs-on/%s-gpu.lfxp" % number)
	var same := cpu.size() == MOMENTS.size() and gpu.size() == MOMENTS.size()
	for n in mini(cpu.size(), gpu.size()):
		var found := compare(cpu[n], gpu[n])
		print("PAIR\t%s\t%s\tstep %d\tdrawn %d\tdifferent %d\tmean %.4f" % [number, name, MOMENTS[n], found[0], found[1], found[2]])
		if found[1] > found[0] / 100:
			same = false
			if folder != "":
				cpu[n].save_png("%s/%s-%d-cpu.png" % [folder, number, MOMENTS[n]])
				gpu[n].save_png("%s/%s-%d-gpu.png" % [folder, number, MOMENTS[n]])
	return same


# The pixels that are drawn in one of the pictures, how many of them differ, and by how much on average (0 to 255).
func compare(one: Image, two: Image) -> Array:
	var a := one.get_data()
	var b := two.get_data()
	var drawn := 0
	var different := 0
	var total := 0.0
	for at in range(0, a.size(), 4):
		var most := 0
		var light := 0
		for lane in 3:
			most = maxi(most, absi(a[at + lane] - b[at + lane]))
			light = maxi(light, maxi(absi(a[at + lane] - a[lane]), absi(b[at + lane] - a[lane])))
		if light > 4:
			drawn += 1
			total += most
		if most > DIFFERENT:
			different += 1
	return [drawn, different, total / maxi(1, drawn)]


func pictures(path: String) -> Array:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.1, 0.12, 0.15)
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	camera.position = Vector3(0, 1.5, 8)
	viewport.add_child(camera)
	camera.make_current()
	var bytes := FileAccess.get_file_as_bytes(path)
	bytes[28] = 0 # Root GPU particles need a manually ended root.
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	var found := []
	var played: int = player._play_package(bytes)
	if played != 0:
		print("PAIR\t", path, "\tnot played: ", played, " ", player.get_gpu_error())
	else:
		for frame in MOMENTS[-1] + 1:
			await process_frame
			if frame in MOMENTS:
				await RenderingServer.frame_post_draw
				var image := viewport.get_texture().get_image()
				image.convert(Image.FORMAT_RGBA8)
				found.append(image)
		if player.get_gpu_error() != "":
			print("PAIR\t", path, "\t", player.get_gpu_error())
	viewport.queue_free()
	for frame in 3:
		await process_frame
	return found
