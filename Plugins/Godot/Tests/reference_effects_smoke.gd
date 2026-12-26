extends SceneTree

# #163 The reference effects (Effect Graph only) play in Godot, same expectations as Unreal's
# Libera.Runtime.ReferenceEffects and Unity's LiberaReferenceEffectsVerification: each package plays, every advance
# succeeds, CPU particles appear within the first second, and a looping effect (byte 28 = 0: no auto-end when idle) is
# still playing after it. Nothing is bound: the ribbons (Trail, Beam) draw with the built-in ribbon material, as in
# Unity and Unreal (#211).
# #422: before that, the Trail starts without a camera: its sprites and its time run, and the ribbon, which faces the
# camera, is drawn as soon as there is one.
# Fixtures: LiberaFx.Tests --particle-sample-fixtures <dir>; copy <dir>/Reference*.lfxp
# next to this script (smokes.json lists them).

const NAMES := ["ReferenceFire", "ReferenceSmoke", "ReferenceSparks", "ReferenceExplosion",
	"ReferenceMuzzleFlash", "ReferenceMagicCircle", "ReferencePortal", "ReferenceTrail",
	"ReferenceLandingDust", "ReferenceSplash", "ReferenceAura", "ReferenceBeam", "ReferenceToonFlame",
	"ReferenceMagicFire", "SimpleFlame", "CandleFlame", "FlameInWind", "GpuRibbonSleeve"]


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	camera.position = Vector3(0, 2, 12)
	if not check_without_camera(camera):
		return
	root.add_child(camera)
	camera.make_current()
	for name in NAMES:
		var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if not check(not bytes.is_empty(), name + ".lfxp exists"):
			return
		var looping: bool = bytes[28] == 0
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(player)
		if not check(player._play_package(bytes) == 0, "Play " + name + ": " + player.get_gpu_error()):
			return
		player.set_process_internal(false)
		var peak := 0
		for frame in 60:
			# A short one-shot (Muzzle Flash) ends inside the second; it is not advanced after that.
			if not player.is_playing():
				break
			if not check(player._advance(1.0 / 60.0) == 0, name + " advances (frame " + str(frame) + ")"):
				return
			peak = max(peak, int(player.get_statistics().get("cpu_particles", 0)))
		print("OBS: ", name, " peak CPU particles ", peak, " looping ", looping, " playing ", player.is_playing())
		if not check(peak > 0, name + " makes CPU particles in its first second"):
			return
		if looping and not check(player.is_playing(), name + " (looping) is still playing after 1 s"):
			return
		player.stop()
		player.free()
	print("PASS: the ", NAMES.size(), " reference effects play in Godot")
	quit(0)


# Leaves camera outside the tree.
func check_without_camera(camera: Camera3D) -> bool:
	if not check(root.get_camera_3d() == null, "The test starts without a camera"):
		return false
	var bytes := FileAccess.get_file_as_bytes("res://ReferenceTrail.lfxp")
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	if not check(player._play_package(bytes) == 0, "The Trail starts without a camera: " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	for phase in ["no camera yet", "with a camera", "the camera is gone"]:
		var has_camera: bool = phase == "with a camera"
		if has_camera:
			root.add_child(camera)
			camera.make_current()
		elif camera.is_inside_tree():
			root.remove_child(camera)
		for frame in 30:
			if not check(player._advance(1.0 / 60.0) == 0, "The Trail advances (%s, frame %d)" % [phase, frame]):
				return false
		var vertices := int(player.get_render_stats().get("ribbon_vertices", 0))
		var sprites := int(player.get_statistics().get("cpu_particles", 0))
		print("OBS: Trail, ", phase, ": ribbon vertices ", vertices, " CPU particles ", sprites)
		if not check(player.is_playing() and sprites > 0, "The Trail's sprites play (%s)" % phase):
			return false
		if not check((vertices > 0) == has_camera, "The ribbon has a strip only with a camera (%s): %d" % [phase, vertices]):
			return false
	player.stop()
	player.free()
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
