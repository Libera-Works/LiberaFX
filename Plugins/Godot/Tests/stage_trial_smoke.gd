extends SceneTree

# #562, trial of step d: each CPU particle of a sample beside the same card as a GPU particle (CommentImageSmokeTests
# --stage-trial-fixtures). Prints a line for each pair; it judges nothing.

const GpuParticles := preload("res://gpu_particles.generated.gd")
const FRAMES := 45
var few := false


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
	# The first play would start outside of a frame and be a step behind the others.
	for frame in 3:
		await process_frame
	few = not FileAccess.file_exists("res://stage-trial/010.txt")
	while FileAccess.file_exists("res://stage-trial/%03d.txt" % number):
		await pair("%03d" % number)
		number += 1
	print("PASS: stage trial, %d pairs" % number)
	quit(0)


# Two runs step by step, as arrays of the CPU's form: where the distance of a particle grows by more than ten times in one step, its
# way before and after. And how far two CPU runs go apart when the origin of the fields is moved by a millionth.
func ways(name: String, what: String, one: Array, two: Array) -> void:
	var before := 1e-6
	for n in mini(one.size(), two.size()):
		var other := {}
		for k in two[n].size() / 10:
			other[int(two[n][k * 10])] = place(two[n], k)
		var worst := 0.0
		var id := 0
		for k in one[n].size() / 10:
			var who := int(one[n][k * 10])
			if other.has(who) and place(one[n], k).distance_to(other[who]) > worst:
				worst = place(one[n], k).distance_to(other[who])
				id = who
		print("WAY\t%s\t%s\tstep %d\tworst %s of id %d" % [name, what, n, worst, id])
		if worst > before * 10:
			for m in range(maxi(0, n - 3), mini(one.size(), n + 2)):
				print("JUMP\t%s\t%s\tid %d step %d\t%s\t%s" % [name, what, id, m, of(one[m], id), of(two[m], id)])
		before = maxf(before, worst)


func place(looks_at: PackedFloat64Array, k: int) -> Vector3:
	return Vector3(looks_at[k * 10 + 1], looks_at[k * 10 + 2], looks_at[k * 10 + 3])


func of(looks_at: PackedFloat64Array, id: int) -> Array:
	for k in looks_at.size() / 10:
		if int(looks_at[k * 10]) == id:
			var at := place(looks_at, k)
			return ["%.7f %.7f %.7f" % [at.x, at.y, at.z], "from the origin %.7f" % at.length()]
	return []


func as_cpu(read: Dictionary) -> PackedFloat64Array:
	var state: PackedByteArray = (read["state"] as PackedFloat32Array).to_byte_array()
	var out := PackedFloat64Array()
	for slot in int(read["capacity"]):
		if GpuParticles.alive(state, slot):
			var at := GpuParticles.position(state, slot)
			out.append_array([slot + 1, at.x, at.y, at.z, 0, 0, 0, 0, 0, 0])
	return out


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
	# One after the other: two that play together would gather each other's World Fields.
	var cpu := await looks("res://stage-trial/%s-cpu.lfxp" % name, system)
	var gpu := await looks("res://stage-trial/%s-gpu.lfxp" % name, "")
	if few:
		ways(name, "gpu", cpu, gpu.map(as_cpu))
		var moved := "res://stage-trial/%s-moved.lfxp" % name
		if FileAccess.file_exists(moved):
			ways(name, "moved", cpu, await looks(moved, system))
	var first := true
	for n in mini(cpu.size(), gpu.size()):
		var apart: float = compare(name, "step %d" % n if few else ["early", "late"][n], cpu[n], gpu[n], first)
		if few and first and apart > 1e-5:
			print("FIRST\t%s\tstep %d: position %s" % [name, n, apart])
			first = false


# With a few pairs only, the first particles step by step.
func follow(path: String, frame: int, player: Variant, system: String) -> void:
	if system != "":
		var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", system)
		for n in mini(2, cpu.size() / 10):
			print("STEP\t%s\t%d\t%s" % [path.get_file(), frame, cpu.slice(n * 10, n * 10 + 4)])
		return
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	var state: PackedByteArray = (read["state"] as PackedFloat32Array).to_byte_array()
	for slot in 2:
		if GpuParticles.alive(state, slot):
			print("STEP\t%s\t%d\t%s %s age %s" % [path.get_file(), frame, slot + 1, GpuParticles.position(state, slot), GpuParticles.age(state, slot)])


func looks(path: String, system: String) -> Array:
	var player: Variant = play(path, system == "")
	if player == null:
		return []
	var found := []
	for frame in FRAMES:
		await process_frame
		if few and frame < 14:
			follow(path, frame, player, system)
		if few or frame == 5 or frame == FRAMES - 1:
			found.append(player.call("_test_read_gpu_particles", 0) if system == "" else player.call("_test_read_cpu_particles", system))
	player.queue_free()
	await process_frame
	for frame in (1000 if few else 0): # the wind that an effect leaves in the World fades within 15 seconds
		await process_frame
	return found


# Particle n of the CPU is slot (n - 1) of the GPU's ring, so each is compared with itself.
func compare(name: String, when: String, cpu: PackedFloat64Array, read: Dictionary, tell := true) -> float:
	if read.get("result", -1) != 0:
		print("PAIR\t", name, "\t", when, "\tno readback: ", read.get("error", ""))
		return 0.0
	var state: PackedByteArray = (read["state"] as PackedFloat32Array).to_byte_array()
	var capacity := int(read["capacity"])
	var alive := 0
	for index in capacity:
		if GpuParticles.alive(state, index):
			alive += 1
	var count := cpu.size() / 10
	var worst := [0.0, 0.0, 0.0]
	var detail := ["", "", ""]
	var looked := 0
	var lost := 0
	var gone := []
	for n in count:
		var id := int(cpu[n * 10])
		var slot := (id - 1) % capacity
		if not GpuParticles.alive(state, slot):
			lost += 1
			gone.append([id, GpuParticles.age(state, slot), GpuParticles.lifetime(state, slot)])
			continue
		looked += 1
		var place := Vector3(cpu[n * 10 + 1], cpu[n * 10 + 2], cpu[n * 10 + 3])
		var there := GpuParticles.position(state, slot)
		var color := GpuParticles.color(state, slot)
		var size := GpuParticles.size(state, slot)
		var differs := [place.distance_to(there) / maxf(1.0, place.length()), 0.0, 0.0]
		for lane in 4:
			differs[1] = maxf(differs[1], absf(color[lane] - cpu[n * 10 + 4 + lane]) / maxf(1.0, absf(cpu[n * 10 + 4 + lane])))
		for lane in 2:
			differs[2] = maxf(differs[2], absf(size[lane] - cpu[n * 10 + 8 + lane]) / maxf(1.0, absf(cpu[n * 10 + 8 + lane])))
		for what in 3:
			if differs[what] > worst[what]:
				worst[what] = differs[what]
				detail[what] = "id %d age %s life %s cpu %s gpu %s %s %s" % [id, GpuParticles.age(state, slot), GpuParticles.lifetime(state, slot), cpu.slice(n * 10 + 1, n * 10 + 10), there, color, size]
	print("PAIR\t%s\t%s\tcpu %d gpu %d looked %d position %s color %s size %s" % [name, when, count, alive, looked, worst[0], worst[1], worst[2]])
	for what in 3:
		if worst[what] > (1e-5 if few else 1e-3) and tell:
			print("WORST\t%s\t%s\t%s\t%s" % [name, when, ["position", "color", "size"][what], detail[what]])
	if lost > 0 or alive != count:
		print("LOST\t%s\t%s\t%d of the CPU's are not alive on the GPU: %s" % [name, when, lost, gone.slice(0, 4)])
	return worst[0]
