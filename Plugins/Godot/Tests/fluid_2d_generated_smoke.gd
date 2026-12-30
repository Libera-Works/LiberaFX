extends "res://fluid_2d_gpu_smoke.gd"


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	# The consumer is one 1 m sprite at the origin (Godot units are metres): frame it.
	(viewport.get_child(0) as Camera3D).size = 4.0
	var player: Variant = load_player(viewport)
	var package := FileAccess.get_file_as_bytes("res://generated-output.lfxp")
	if not check(player._play_package(package) == 0, "Generated resource package loads: " + player.get_gpu_error()):
		return
	player.set_process_internal(false)
	for step in range(30):
		if not check(player._advance(1.0 / 60.0) == 0, "Generated resource frame advances: " + player.get_gpu_error()):
			return
		await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
	var generated: Dictionary = await capture(viewport, true)
	# The program declares the generated DyeOutput slot (bound, as in Unreal); the sprite itself draws its
	# material (sprite-materials.md: textures reach sprites through materials only), so count every color.
	if not check(generated.colored > 10, "GPU consumer with a generated texture slot draws its sprite: " + str(generated)):
		return
	var particles: Dictionary = player._test_read_gpu_particles(0)
	if not check(particles.get("result", -1) == 0, "Generated consumer has GPU particle storage"):
		return
	var peer: Variant = load_player(viewport)
	if not check(peer._play_package(package) == 0, "Independent generated resource scope loads"):
		return
	peer.set_process_internal(false)
	player.stop()
	var blank: Dictionary = await capture(viewport, true)
	if not check(blank.colored == 0, "Retirement clears the consumer; sibling source remains initially blank"):
		return
	for step in range(30):
		if not check(peer._advance(1.0 / 60.0) == 0, "Sibling consumer survives producer retirement"):
			return
		await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
	var surviving: Dictionary = await capture(viewport, true)
	if not check(surviving.colored == generated.colored, "Independent scope has the same deterministic output"):
		return
	peer.stop()
	if not check(player._play_package(package) == 0 and player._advance(0.0) == 0, "Generated resource scope restarts"):
		return
	player.set_process_internal(false)
	var restarted: Dictionary = await capture(viewport, true)
	if not check(restarted.colored == 0, "Restart clears generated storage"):
		return
	player.stop()
	if not check(player._play_package(FileAccess.get_file_as_bytes("res://fluid-only.lfxp")) == 0, "Automatic plane control loads"):
		return
	player.set_process_internal(false)
	for step in range(30):
		if not check(player._advance(1.0 / 60.0) == 0, "Control advances"):
			return
		await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
	# The fixture plane is 100 m (sizeScale 100): frame it 100x wider so it lands where a 1 m plane would.
	(viewport.get_child(0) as Camera3D).size = 400.0
	var control: Dictionary = await capture(viewport)
	# The sprite no longer shows the dye (its material does), so only the automatic plane's draw is checked.
	if not check(control.colored > 10, "Automatic fluid plane draws the dye: " + str(control)):
		return
	print("PASS generated GPU texture: consumer=", generated, "; source plane=", control, "; independent retirement and fresh restart")
	player.stop()
	quit(0)
