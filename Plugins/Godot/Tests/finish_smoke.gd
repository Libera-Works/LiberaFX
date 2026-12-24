extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #290 Finish (docs/design/game-api.md §6), the same checks as Unreal's Libera.Runtime.Finish and Unity's
# LiberaFinishVerification. Fixtures: LiberaFx.Tests --finish-fixtures <dir> (Tests/FinishFixtures.cs): finish.lfxp (a CPU
# and a GPU system at the root, 2 s particles, a 10 s Spawnable instance), finish-forever.lfxp (a GPU burst that never
# dies) and finish-auto.lfxp (a GPU burst of 0.5 s, End automatically when idle on); finish-delayed.lfxp is that burst
# behind On Start and a Delay of 0.5 s. Every particle writes what it reads from Finish State into its position, (side + Is Finishing, Time Since Finish, Progress), and its Render Graph shows
# white x (1 - Progress). finish-gpu-rockets(-auto).lfxp and finish-cpu-rockets.lfxp: 8 rockets whose deaths make 24 (GPU)
# or 40 (CPU) sparks each. finish-launch.lfxp: a launch of 0.5 s whose own end starts a flight without an end; the Signal
# "hit" ends that and starts an explosion of 0.5 s. Needs LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).

const STEP := 1.0 / 60.0
const SIDE := 3.0

var ids := {}
var heard: Array[String] = []
var holder: Node3D


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	if not check(RenderingServer.get_rendering_device() != null, "GPU particles need a RenderingDevice"):
		return
	for line in FileAccess.get_file_as_string("res://finish.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2:
			ids[words[0]] = words[1]
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color.BLACK
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var camera := Camera3D.new()
	camera.environment = environment
	root.add_child(camera)
	camera.position = Vector3(0, 0, 8)
	camera.make_current()
	holder = Node3D.new()
	root.add_child(holder)
	if await values_and_fade() and await forever() and await automatic() and await delayed() and await rockets() and launch() and await finish_and_stop():
		print("PASS: Godot Finish waits for GPU particles, fades by Progress, keeps its time and is not Stop")
		quit(0)


# Without a time Finish waits for the GPU particles (2 s). A second one with a time shortens that, and Progress with it.
func values_and_fade() -> bool:
	var player: Variant = play("finish")
	if player == null:
		return false
	for frame in 30:
		if not check(player._advance(STEP) == 0, "Play: " + player.get_gpu_error()):
			return false
	if not check_particles(player, false, 0.0, 0.0, "before Finish"):
		return false
	var bright := await brightness()
	if not check(bright.x > 0.5 and bright.y > 0.5, "CPU and GPU sprites are white before Finish: " + str(bright)):
		return false
	if not check(player.finish() == 0, "Finish"):
		return false
	for frame in 30:
		if not check(player._advance(STEP) == 0 and player.is_playing(), "Finish waits for the GPU particles"):
			return false
	if not check_particles(player, true, 0.5, 0.25, "0.5 s after Finish"):
		return false
	if not check(player.finish(1.0) == 0, "A second Finish with a time"):
		return false
	for frame in 12:
		player._advance(STEP)
	# 0.7 s of 1.5 s: the wait is now 0.5 + 1.
	if not check_particles(player, true, 0.7, 0.7 / 1.5, "after a second, shorter Finish"):
		return false
	var middle := await brightness()
	for frame in 46:
		player._advance(STEP)
	var late := await brightness()
	print("OBS: CPU / GPU sprite brightness before %s, at progress 0.47 %s, at 0.98 %s" % [bright, middle, late])
	if not check(player.is_playing() and middle.x < bright.x * 0.95 and middle.y < bright.y * 0.95 and late.x < 0.35 and late.y < 0.35
			and absf(middle.x - middle.y) < 0.05 and absf(late.x - late.y) < 0.05, "CPU and GPU sprites fade alike by Progress"):
		return false
	for frame in 3:
		player._advance(STEP)
	if not check(not player.is_playing() and heard == ["ownerEnded", "finished"],
			"The effect ends when the time runs out, naturally: " + str(heard)):
		return false
	return done(player)


# No longest lifetime: without a time the effect ends at once, with one the particles live until then.
func forever() -> bool:
	for seconds in [-1.0, 0.5]:
		var player: Variant = play("finish-forever")
		if player == null:
			return false
		for frame in 5:
			player._advance(STEP)
		if not check(player.finish(seconds) == 0, "Finish(%s)" % seconds):
			return false
		var frames := 0
		while player.is_playing() and frames < 120:
			if seconds > 0.0 and frames > 0 and not check_particles(player, true, frames * STEP, frames * STEP / seconds, "forever, frame %d" % frames):
				return false
			player._advance(STEP)
			frames += 1
		var wanted := 0 if seconds < 0.0 else 30
		if not check(absi(frames - wanted) <= 1 and heard == ["finished"],
				"Finish(%s) ends particles that live forever after %d frames, not %d: %s" % [seconds, wanted, frames, heard]):
			return false
		done(player)
	return true


# End automatically when idle: plays with GPU particles at the root, waits for them, and sets Finish State.
func automatic() -> bool:
	var player: Variant = play("finish-auto")
	if player == null:
		return false
	var frames := 0
	var read := false
	while player.is_playing() and frames < 120:
		if frames == 20:
			var particles := gpu_particles(player)
			read = particles.size() == 16 and particles[0].x > SIDE + 0.5 and particles[0].y > 0.2 and particles[0].z > 0.4
		player._advance(STEP)
		frames += 1
	if not check(read, "The GPU particles live and read Finish State while the effect ends by itself"):
		return false
	if not check(frames >= 30 and frames <= 33 and heard == ["finished"], "The automatic end waits for 0.5 s particles: %d frames, %s" % [frames, heard]):
		return false
	return done(player)


# A Delay at the root holds the effect: the burst after it is drawn, and the effect ends with its last particle.
func delayed() -> bool:
	var player: Variant = play("finish-delayed")
	if player == null:
		return false
	var frames := 0
	var before := -1
	var burst := 0
	var drawn := 0.0
	while player.is_playing() and frames < 180:
		if frames == 25:
			before = gpu_particles(player).size()
		elif frames == 36:
			burst = gpu_particles(player).size()
			drawn = (await brightness()).y
		player._advance(STEP)
		frames += 1
	print("OBS: behind a Delay: %d GPU particles before it, %d after it, brightness %f, the end after %d frames" % [before, burst, drawn, frames])
	if not check(before == 0 and burst == 16 and drawn > 0.3, "The GPU burst behind a Delay is born and drawn"):
		return false
	if not check(frames >= 60 and frames <= 64 and heard == ["finished"], "The effect ends with the last particle: %d frames, %s" % [frames, heard]):
		return false
	return done(player)


# After Finish no spark is born from the next step on, counted on the GPU or on the CPU; the effect that ends by itself
# still bursts. GPU rockets die every third step from 0.3 s on, so one of three steps in a row has deaths waiting.
func rockets() -> bool:
	for at in [10, 26, 27, 28]:
		var player: Variant = play("finish-gpu-rockets")
		if player == null:
			return false
		for frame in at:
			player._advance(STEP)
		var before := spark_births(player)
		player.finish()
		for frame in 40:
			player._advance(STEP)
		var after := spark_births(player)
		print("OBS: GPU sparks born up to Finish after step %d: %d, 40 steps later %d" % [at, before, after])
		if not check(before == after and (before == 0) == (at == 10) and before < 192 and player.is_playing(),
				"GPU rockets in the air at Finish do not burst"):
			return false
		done(player)
	var ending: Variant = play("finish-gpu-rockets-auto")
	if ending == null:
		return false
	var births := 0
	var frames := 0
	while ending.is_playing() and frames < 400:
		ending._advance(STEP)
		frames += 1
		if frames == 60:
			births = spark_births(ending)
	print("OBS: ending by itself: %d GPU sparks born, %d frames" % [births, frames])
	if not check(births == 192 and frames >= 242 and frames <= 246, "An effect that ends by itself still bursts, and waits for the sparks"):
		return false
	done(ending)
	for finishing in [false, true]:
		var player: Variant = play("finish-cpu-rockets")
		if player == null:
			return false
		for frame in 20:
			player._advance(STEP)
		if finishing:
			player.finish()
		var sparks := 0
		for frame in 20:
			player._advance(STEP)
			if player.is_playing():
				sparks = maxi(sparks, (player.call("_test_read_cpu_particles", ids["finish-cpu-rockets.sparks"]) as PackedFloat64Array).size() / 10)
		print("OBS: CPU sparks, Finish called %s: %d" % [finishing, sparks])
		if not check(sparks == (0 if finishing else 320), "CPU rockets burst, and not after Finish"):
			return false
		done(player)
	return true


# End automatically when idle: the launch's own end starts the flight, the game's Signal ends that, and the effect is over
# with the explosion. It neither ends nor refuses the Signal before.
func launch() -> bool:
	var player: Variant = play("finish-launch")
	if player == null:
		return false
	for frame in 90:
		player._advance(STEP)
	if not check(player.is_playing() and heard.is_empty(), "The flight goes on until the Signal"):
		return false
	if not check(player.send_signal("hit") == 0, "The effect takes the game's Signal"):
		return false
	var frames := 0
	while player.is_playing() and frames < 120:
		player._advance(STEP)
		frames += 1
	print("OBS: the effect ends %d frames after the Signal" % frames)
	if not check(frames >= 29 and frames <= 32 and heard == ["finished"],
			"The explosion plays, then the effect ends: %d frames, %s" % [frames, heard]):
		return false
	return done(player)


func spark_births(player: Variant) -> int:
	for index in 2:
		var state: Dictionary = player.call("_test_read_gpu_particles", index)
		if state.get("result", -1) == 0 and state["capacity"] == 512:
			return (state["spawn_state"] as PackedByteArray).decode_u32(12)
	return -1


# The same effect ended by Finish(0) and by Stop.
func finish_and_stop() -> bool:
	for way in ["finish", "stop", "both"]:
		var player: Variant = play("finish")
		if player == null:
			return false
		for frame in 5:
			player._advance(STEP)
		if way == "finish":
			player.finish(0.0)
			player._advance(STEP)
		elif way == "both":
			player.finish(1.0)
			for frame in 5:
				player._advance(STEP)
		if way != "finish":
			player.stop()
		await process_frame
		var wanted: Array = {"finish": ["ownerEnded", "finished"], "stop": [], "both": ["ownerEnded"]}[way]
		if not check(not player.is_playing() and heard == wanted, "%s: the game hears %s, not %s" % [way, wanted, heard]):
			return false
		done(player)
	return true


func play(package_name: String) -> Variant:
	heard = []
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % package_name)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	player.signal_received.connect(func(event: RefCounted) -> void:
		if event.instance_id == "0":
			heard.append(event.name))
	if not check(player._play_package(bytes) == 0, "Play %s: %s" % [package_name, player.get_gpu_error()]):
		return null
	player.set_process_internal(false)
	return player


func done(player: Variant) -> bool:
	player.free()
	return true


func gpu_particles(player: Variant) -> Array[Vector3]:
	var result: Array[Vector3] = []
	var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
	if gpu.get("result", -1) != 0:
		return result
	var state: PackedFloat32Array = gpu["state"]
	var bytes := state.to_byte_array()
	for index in int(gpu["capacity"]):
		if GpuParticles.alive(bytes, index):
			result.append(GpuParticles.position(bytes, index))
	return result


func check_particles(player: Variant, finishing: bool, time: float, progress: float, when: String) -> bool:
	var offset := Vector3(1.0 if finishing else 0.0, time, progress)
	var gpu := gpu_particles(player)
	var worst := 0.0
	for position in gpu:
		worst = maxf(worst, position.distance_to(Vector3(SIDE, 0, 0) + offset))
	var count := 0
	if ids.has("finish.cpu"):
		var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", ids["finish.cpu"])
		count = cpu.size() / 10
		for index in count:
			worst = maxf(worst, Vector3(cpu[index * 10 + 1], cpu[index * 10 + 2], cpu[index * 10 + 3]).distance_to(Vector3(-SIDE, 0, 0) + offset))
	print("OBS: %s: CPU %d, GPU %d particles, worst distance from (finishing, time, progress) = %s: %f" % [when, count, gpu.size(), offset, worst])
	return check(not gpu.is_empty() and worst < 1e-3, when + ": CPU and GPU particles read the same Finish State")


# The brightest pixel of the left half (CPU) and of the right half (GPU).
func brightness() -> Vector2:
	for frame in 3:
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = root.get_texture().get_image()
	image = load("res://liberafx_test_capture.gd").save(image, "finish")
	var result := Vector2.ZERO
	for y in range(0, image.get_height(), 4):
		for x in range(0, image.get_width(), 4):
			var value := image.get_pixel(x, y).r
			if x * 2 < image.get_width():
				result.x = maxf(result.x, value)
			else:
				result.y = maxf(result.y, value)
	return result


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
