extends SceneTree

# #562, trial of step d: each CPU particle of a sample beside the same card as a GPU particle (CommentImageSmokeTests
# --stage-trial-fixtures). Prints a line for each pair; it judges nothing.

const GpuParticles := preload("res://gpu_particles.generated.gd")
const FRAMES := 45


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var number := 0
	while FileAccess.file_exists("res://stage-trial/%03d.txt" % number):
		await pair("%03d" % number)
		number += 1
	print("PASS: stage trial, %d pairs" % number)
	quit(0)


func play(path: String, gpu: bool) -> Variant:
	var bytes := FileAccess.get_file_as_bytes(path)
	if gpu:
		bytes[28] = 0 # Root GPU particles need a manually ended root.
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var played: int = player._play_package(bytes)
	if played != 0:
		print("PAIR\t", path, "\tnot played: ", played, " ", player.get_gpu_error())
		player.queue_free()
		return null
	return player


func pair(name: String) -> void:
	var system := FileAccess.get_file_as_string("res://stage-trial/%s.txt" % name).strip_edges()
	var one: Variant = play("res://stage-trial/%s-cpu.lfxp" % name, false)
	var two: Variant = play("res://stage-trial/%s-gpu.lfxp" % name, true)
	if one != null and two != null:
		for frame in FRAMES:
			await process_frame
			if frame == 5:
				compare(name, "early", one, two, system)
		compare(name, "late", one, two, system)
	for player in [one, two]:
		if player != null:
			player.queue_free()
	await process_frame


func compare(name: String, when: String, one: Variant, two: Variant, system: String) -> void:
	var cpu: PackedFloat64Array = one.call("_test_read_cpu_particles", system)
	var read: Dictionary = two.call("_test_read_gpu_particles", 0)
	if read.get("result", -1) != 0:
		print("PAIR\t", name, "\t", when, "\tno readback: ", read.get("error", ""), " ", two.get_gpu_error())
		return
	var state: PackedByteArray = (read["state"] as PackedFloat32Array).to_byte_array()
	var gpu: Array[int] = []
	for index in int(read["capacity"]):
		if GpuParticles.alive(state, index):
			gpu.append(index)
	var count := cpu.size() / 10
	var worst := 0.0
	var worst_color := 0.0
	var worst_size := 0.0
	var looked := 0
	for n in range(0, count, maxi(1, count / 200)):
		var place := Vector3(cpu[n * 10 + 1], cpu[n * 10 + 2], cpu[n * 10 + 3])
		var best := INF
		var found := -1
		for index in gpu:
			var distance := place.distance_squared_to(GpuParticles.position(state, index))
			if distance < best:
				best = distance
				found = index
		if found < 0:
			continue
		looked += 1
		worst = maxf(worst, sqrt(best) / maxf(1.0, place.length()))
		var color := GpuParticles.color(state, found)
		for lane in 4:
			worst_color = maxf(worst_color, absf(color[lane] - cpu[n * 10 + 4 + lane]) / maxf(1.0, absf(cpu[n * 10 + 4 + lane])))
		var size := GpuParticles.size(state, found)
		for lane in 2:
			worst_size = maxf(worst_size, absf(size[lane] - cpu[n * 10 + 8 + lane]) / maxf(1.0, absf(cpu[n * 10 + 8 + lane])))
	print("PAIR\t%s\t%s\tcpu %d gpu %d looked %d position %.1e color %.1e size %.1e" % [name, when, count, gpu.size(), looked, worst, worst_color, worst_size])
