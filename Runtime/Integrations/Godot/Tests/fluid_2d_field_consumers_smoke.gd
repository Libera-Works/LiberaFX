extends "res://fluid_2d_gpu_smoke.gd"


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var owner := Node3D.new()
	root.add_child(owner)
	var player: Variant = load_player(owner)
	player.set_process(false)
	# Fields (#82) run on Unreal first: Godot must refuse the package explicitly.
	for mode: String in ["generated-fields", "generated-mask"]:
		var result: int = player.play_package(FileAccess.get_file_as_bytes("res://" + mode + ".lfxp"))
		var message: String = player.get_gpu_error()
		if not check(result != 0 and message.contains("Fields"), mode + " field consumer is rejected: " + message):
			return
		player.stop()
		print("PASS field consumer rejected on Godot: ", mode)
	quit(0)

