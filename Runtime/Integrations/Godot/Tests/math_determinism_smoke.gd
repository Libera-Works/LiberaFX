extends SceneTree

# #144 cross-platform determinism (docs/design/vm-typed-values.md, "Determinism rules"): Core's deterministic math
# functions and every VM table operation, compiled into this GDExtension with Godot's build flags, must give the golden
# result bits (no fast-math, no FMA contraction). Runs headless.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var report: Dictionary = ClassDB.class_call_static("LiberaEffectPlayer", "math_determinism_check")
	print("OBS math determinism ", report)
	if report.get("matches", false) and report.get("contraction_off", false):
		print("PASS: Godot's Core build reproduces the golden math and VM operation bits")
		quit(0)
	else:
		push_error("FAIL: the Godot Core build changed math results: " + str(report))
		quit(1)
