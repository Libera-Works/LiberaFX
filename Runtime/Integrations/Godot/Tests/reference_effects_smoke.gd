extends SceneTree

# #163 The reference effects (Effect Graph only) play in Godot, same expectations as Unreal's
# Libera.Runtime.ReferenceEffects and Unity's LiberaReferenceEffectsVerification: each package plays, every advance
# succeeds, CPU particles appear within the first second, and a looping effect (byte 28 = 0: no auto-end when idle) is
# still playing after it. Nothing is bound: the ribbons (Trail, Beam) draw with the built-in ribbon material, as in
# Unity and Unreal (#211).
# Fixtures: LIBERAFX_AUTHORING_SAMPLE_FIXTURES=<dir> LiberaFx.Tests --particle-samples; copy <dir>/Reference*.lfxp
# next to this script (smokes.json lists them).

const NAMES := ["ReferenceFire", "ReferenceSmoke", "ReferenceSparks", "ReferenceExplosion", "ReferenceHitImpact",
	"ReferenceMuzzleFlash", "ReferenceMagicCircle", "ReferenceRainSnow", "ReferencePortal", "ReferenceTrail",
	"ReferenceLandingDust", "ReferenceSplash", "ReferenceAura", "ReferenceBeam", "ReferenceToonFlame"]


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 2, 12)
	camera.make_current()
	for name in NAMES:
		var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if not check(not bytes.is_empty(), name + ".lfxp exists"):
			return
		var looping: bool = bytes[28] == 0
		var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
		root.add_child(player)
		if not check(player.play_package(bytes) == 0, "Play " + name + ": " + player.get_gpu_error()):
			return
		player.set_process(false)
		var peak := 0
		for frame in 60:
			# A short one-shot (Hit Impact, 0.3 s) ends inside the second; it is not advanced after that.
			if not player.is_playing():
				break
			if not check(player.advance(1.0 / 60.0) == 0, name + " advances (frame " + str(frame) + ")"):
				return
			peak = max(peak, int(player.get_effect_statistics().get("cpu_particles", 0)))
		print("OBS: ", name, " peak CPU particles ", peak, " looping ", looping, " playing ", player.is_playing())
		if not check(peak > 0, name + " makes CPU particles in its first second"):
			return
		if looping and not check(player.is_playing(), name + " (looping) is still playing after 1 s"):
			return
		player.stop()
		player.free()
	print("PASS: the ", NAMES.size(), " reference effects play in Godot")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
