extends SceneTree

# #562: an effect draws the same picture when one of its Particle cards runs on the GPU instead of the CPU (CommentImageSmokeTests
# --runs-on-fixtures). Each pair plays one after the other, step by step. Compared are how many particles live after each step, where
# the particles of the card are, and the pictures of two moments.

const GpuParticles := preload("res://gpu_particles.generated.gd")
const SIZE := Vector2i(480, 270)
const MOMENTS := [20, 60]
const DIFFERENT := 12 # of 255, in one channel
var counts := [[], []]
var places := [[], []]
var systems := []
var card := ""
var turn := 0 # 0 = the card on the CPU, 1 = on the GPU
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
	var lines := FileAccess.get_file_as_string("res://runs-on/%s.txt" % number).split("\n")
	var name := lines[0].strip_edges()
	counts = [[], []]
	places = [[], []]
	systems = []
	card = lines[1].strip_edges()
	var wind := lines[2].strip_edges() == "wind"
	for line in lines.slice(3):
		if line.strip_edges() != "":
			systems.append(line.strip_edges())
	turn = 0
	var cpu := await pictures("res://runs-on/%s-cpu.lfxp" % number)
	await settle(wind)
	turn = 1
	var gpu := await pictures("res://runs-on/%s-gpu.lfxp" % number)
	await settle(wind)
	var same := cpu.size() == MOMENTS.size() and gpu.size() == MOMENTS.size()
	if card != "" and not alive(number, name):
		same = false
	for n in mini(cpu.size(), gpu.size()):
		var found := compare(cpu[n], gpu[n])
		print("PAIR\t%s\t%s\tstep %d\tdrawn %d\tdifferent %d\tmean %.4f" % [number, name, MOMENTS[n], found[0], found[1], found[2]])
		if found[1] > found[0] / 100:
			same = false
			if folder != "":
				cpu[n].save_png("%s/%s-%d-cpu.png" % [folder, number, MOMENTS[n]])
				gpu[n].save_png("%s/%s-%d-gpu.png" % [folder, number, MOMENTS[n]])
	return same


# The wind that an effect leaves in the World fades within 15 seconds.
func settle(wind: bool) -> void:
	for frame in (1000 if wind else 0):
		await process_frame


# The living particles of the whole root after each step, and the distance of the card's particles.
func alive(number: String, name: String) -> bool:
	var first := -1
	var most := 0
	var peak := 0
	for step in mini(counts[0].size(), counts[1].size()):
		peak = maxi(peak, counts[0][step])
		var apart := absi(counts[0][step] - counts[1][step])
		if apart > 0 and first < 0:
			first = step
		most = maxi(most, apart)
	var far := 0.0
	var at := -1
	for step in places[0].size() if places[1].size() > 0 else 0:
		for id: int in places[0][step]:
			if places[1][step].has(id):
				var one: Vector3 = places[0][step][id]
				var distance: float = one.distance_to(places[1][step][id]) / maxf(1.0, one.length())
				if distance > far:
					far = distance
				if distance > 1e-3 and at < 0:
					at = step
	if OS.get_environment("LIBERAFX_RUNS_ON_DUMP") != "":
		for step in mini(places[0].size(), places[1].size()):
			if step < 4 or step == at or step == at + 1:
				for id: int in places[0][step].keys().slice(0, int(OS.get_environment("LIBERAFX_RUNS_ON_DUMP"))):
					print("  step %d particle %d: CPU %s GPU %s" % [step, id, places[0][step][id], places[1][step].get(id)])
	print("COUNT\t%s\t%s\tpeak %d\tapart %d\tfrom step %d\tplaces %.6f\tfrom step %d" % [number, name, peak, most, first, far, at])
	return most == 0 and at < 0


func look(player: Variant) -> void:
	var living := 0
	var there := {}
	for system: String in systems:
		var values: PackedFloat64Array = player._test_read_cpu_particles(system)
		living += values.size() / 10
		if system == card and turn == 0:
			for n in values.size() / 10:
				there[int(values[n * 10])] = Vector3(values[n * 10 + 1], values[n * 10 + 2], values[n * 10 + 3])
	var emitter := 0
	var lent := 0
	while true:
		var read: Dictionary = player._test_read_gpu_particles(emitter)
		if read.get("result", -1) != 0:
			break
		if read["borrowed"]: # one more renderer of the emitter in front, which is counted
			emitter += 1
			lent += 1
			continue
		var state: PackedByteArray = (read["state"] as PackedFloat32Array).to_byte_array()
		for slot in int(read["capacity"]):
			if GpuParticles.alive(state, slot):
				living += 1
				if turn == 1:
					there[slot + 1] = GpuParticles.position(state, slot)
		emitter += 1
	counts[turn].append(living)
	# With one GPU system only it is the card. A slot is the number of a birth until the ring is full.
	if emitter - lent == turn:
		places[turn].append(there)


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
	# Not at the origin and turned, so a place that is moved twice, or not at all, shows.
	player.position = Vector3(0.6, 0.3, -0.5)
	player.rotation = Vector3(0, 0.4, 0)
	viewport.add_child(player)
	var found := []
	var played: int = player._play_package(bytes)
	if played != 0:
		print("PAIR\t", path, "\tnot played: ", played, " ", player.get_gpu_error())
	else:
		for frame in MOMENTS[-1] + 1:
			await process_frame
			if card != "":
				look(player)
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
