extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #277 GPU ribbons between two fixed steps (docs/design/time-determinism.md, "GPU ribbons between two steps"), the same
# check as Unreal's Libera.Runtime.FixedStepRibbon and Unity's LiberaFixedStepRibbonVerification. Fixture: LiberaFx.Tests
# --fixed-step-fixtures <dir>; copy fixed-step-ribbon.lfxp and fixed-step-ribbon.txt next to this script. A 60 Hz effect: GPU
# "ribbons" (one particle born in every second step, the last step too) is drawn as a Chain, a Trail, a Shortest Path and a
# Custom Topology; its Chain is also a Point Set that GPU "reader" reads every step.
# Played for 1 s at 144 fps with render interpolation off and on. On: every point of the ribbons is a drawn particle (a
# trail: its newest point), the strips join as many points and segments as without interpolation, and the simulation is the
# same bit for bit: both systems' particles and the published Point Set.
# Needs LIBERAFX_GODOT_TEST_HOOKS and a real RenderingDevice (not headless).

const PARTICLES := 33 # 3 at once and 30 per second for 1 s
const TRAILS := PARTICLES - 1 # the one born in the last step has one trail point: no strip yet


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	if not check(RenderingServer.get_rendering_device() != null, "GPU particles need a RenderingDevice"):
		return
	var draws: Array[String] = []
	for line in FileAccess.get_file_as_string("res://fixed-step-ribbon.txt").strip_edges().split("\n"):
		var words := line.strip_edges().split(" ", false)
		if words.size() == 2 and words[0] == "draw":
			draws.append(words[1])
	if not check(draws.size() == 5, "fixed-step-ribbon.txt names five topology draws"):
		return
	var bytes := FileAccess.get_file_as_bytes("res://fixed-step-ribbon.lfxp")
	if not check(not bytes.is_empty(), "fixed-step-ribbon.lfxp exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 5)
	camera.make_current()
	var plain: Variant = play(bytes, draws.size(), false)
	if plain == null:
		return
	var blended: Variant = play(bytes, draws.size(), true)
	if blended == null:
		return
	# The simulation, the reader of the published ribbon and the Point Set itself.
	if not check(blended["ribbons"]["state"] == plain["ribbons"]["state"], "interpolating: the ribbons' particles are the same bit for bit"):
		return
	if not check(blended["reader"]["state"] == plain["reader"]["state"], "interpolating: the reader's particles are the same bit for bit"):
		return
	if not check(blended["region"] == plain["region"] and not plain["region"].is_empty(), "interpolating: the published ribbon is the same bit for bit"):
		return
	if not check(plain["region"].decode_u32(0) == PARTICLES, "the published ribbon has %d points (%d)" % [PARTICLES, plain["region"].decode_u32(0)]):
		return
	if not check(blended["blend"] > 0.0 and blended["blend"] < 1.0, "interpolating draws between steps (%f)" % blended["blend"]):
		return
	for index in draws.size():
		if not check_draw(draws[index], plain, blended, index):
			return
	print("PASS: Godot draws GPU ribbons between fixed steps; the simulation and the published ribbon stay the same")
	quit(0)


func check_draw(rule: String, plain: Dictionary, blended: Dictionary, index: int) -> bool:
	var off: Dictionary = plain["draws"][index]
	var on: Dictionary = blended["draws"][index]
	print("OBS: %s: points %d / %d, segments %d / %d (off / on)" % [rule, off["counters"][0], on["counters"][0], off["counters"][1], on["counters"][1]])
	if not check(off["counters"][0] > 10 and on["counters"].slice(0, 2) == off["counters"].slice(0, 2),
			rule + " joins what it joined in the last step"):
		return false
	var last := positions(plain["ribbons"]["state"])
	var drawn := positions(blended["ribbons"]["drawn"])
	if rule == "published":
		return check(on["points"] == off["points"], "the published ribbon's points are the last step's bit for bit")
	if rule == "trail":
		return check(holds(off["points"], last) == TRAILS, "trail without interpolation: the newest points are the last step's") and \
			check(holds(on["points"], drawn) == TRAILS,
				"trail: every newest point is its drawn particle (%d of %d)" % [holds(on["points"], drawn), TRAILS])
	return check(shown(off["points"], last) == off["counters"][0], rule + " without interpolation: every point is a particle of the last step") and \
		check(shown(on["points"], drawn) == on["counters"][0],
			"%s: every point is a drawn particle (%d of %d)" % [rule, shown(on["points"], drawn), on["counters"][0]])


# Live particles' positions.
func positions(state: PackedByteArray) -> Array[Vector3]:
	var found: Array[Vector3] = []
	for slot in GpuParticles.count(state):
		if GpuParticles.alive(state, slot):
			found.append(GpuParticles.position(state, slot))
	return found


func near(at: Vector3, list: Array[Vector3]) -> bool:
	for other in list:
		if at.distance_to(other) < 1e-5:
			return true
	return false


func built(points: PackedFloat32Array) -> Array[Vector3]:
	var found: Array[Vector3] = []
	for p in points.size() / 12:
		found.append(Vector3(points[p * 12], points[p * 12 + 1], points[p * 12 + 2]))
	return found


# How many built points are at one of the particles / how many particles are at a built point.
func shown(points: PackedFloat32Array, particles: Array[Vector3]) -> int:
	return built(points).filter(func(at: Vector3) -> bool: return near(at, particles)).size()


func holds(points: PackedFloat32Array, particles: Array[Vector3]) -> int:
	var list := built(points)
	return particles.filter(func(at: Vector3) -> bool: return near(at, list)).size()


# 1 s of frames at 144 fps, then a quarter step more (as fixed_step_smoke): 60 steps.
func play(bytes: PackedByteArray, draw_count: int, interpolate: bool) -> Variant:
	var holder := Node3D.new()
	root.add_child(holder)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	holder.add_child(player)
	if not check(player.set_render_interpolation(interpolate) == 0, "render interpolation %s" % interpolate):
		return null
	if not check(player._play_package(bytes) == 0, "play fixed-step-ribbon: %s" % player.get_gpu_error()):
		return null
	player.set_process_internal(false)
	for frame in 145:
		if not check(player._advance(1.0 / 144.0 if frame < 144 else 1.0 / 240.0) == 0, "frame %d: %s" % [frame, player.get_gpu_error()]):
			return null
	var result := {"blend": player.get_render_blend(), "draws": []}
	var ribbons := -1
	for index in 2:
		var read: Dictionary = player.call("_test_read_gpu_particles", index)
		if not check(read.get("result", -1) == 0, "GPU particle readback: %s" % str(read.get("error", ""))):
			return null
		var state: PackedFloat32Array = read["state"]
		var is_ribbons: bool = read["capacity"] == 64
		if is_ribbons:
			ribbons = index
		result["ribbons" if is_ribbons else "reader"] = {"state": state.to_byte_array(), "drawn": read.get("drawn", PackedByteArray())}
	if not check(ribbons >= 0 and result.has("reader"), "the effect runs the ribbons and their reader"):
		return null
	if not check(positions(result["ribbons"]["state"]).size() == PARTICLES,
			"%d live particles (%d)" % [PARTICLES, positions(result["ribbons"]["state"]).size()]):
		return null
	for index in draw_count:
		var read: Dictionary = player.call("_test_read_gpu_topology", ribbons, index)
		if not check(read.get("result", -1) == 0 and read["topologies"] == draw_count, "topology %d readback: %s" % [index, str(read.get("error", ""))]):
			return null
		result["draws"].append({"counters": read["counters"], "points": read["points"]})
	var sets: Dictionary = player.call("_test_read_gpu_point_sets", ribbons)
	if not check(sets.get("result", -1) == 0 and sets["publishes"].size() == 1, "GPU Point Set readback: " + str(sets.get("error", ""))):
		return null
	result["region"] = sets["publishes"][0]["region"]
	player.stop()
	holder.queue_free()
	return result


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
