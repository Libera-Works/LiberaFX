extends "res://fluid_smoke.gd"

# Fluid grid pool (#123, docs/design/fluid-prealloc.md): LiberaFxFluidPool.prewarm allocates a package's
# grid sets before play; playing it then reuses them (no new allocation), stopping returns them, trim frees
# them, and a cap (fluidMemoryMiB) drops a fluid that does not fit while the effect keeps running.


func stats() -> Dictionary:
	return ClassDB.class_call_static("LiberaFxFluidPool", "statistics")


func pool(method: String, arguments: Array = []) -> Variant:
	return ClassDB.class_call_static.callv(["LiberaFxFluidPool", method] + arguments)


func play_cycle(player: Variant, bytes: PackedByteArray, label: String) -> bool:
	var before := stats()
	if not check(player._play_package(bytes) == 0, label + " plays: " + player.get_gpu_error()):
		return false
	for frame in range(4):
		if not check(player._advance(1.0 / 30.0) == 0, label + " advances: " + player.get_gpu_error()):
			return false
	await process_frame
	var playing := stats()
	print(label, " playing: ", playing)
	if not check(playing.allocations == before.allocations, label + " play allocates no grid after prewarm"):
		return false
	if not check(playing.reuses == before.reuses + 1 and playing.live == before.live + 1, label + " play reuses one idle grid set"):
		return false
	player.stop()
	await process_frame
	await process_frame
	var stopped := stats()
	print(label, " stopped: ", stopped)
	return check(stopped.live == before.live and stopped.idle == before.idle and stopped.allocations == before.allocations,
		label + " stop returns the grid set to the pool")


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	if not check(ClassDB.class_exists("LiberaFxFluidPool"), "LiberaFxFluidPool is registered"):
		return
	if RenderingServer.get_rendering_device() == null:
		print("PASS: no RenderingDevice; the fluid pool is not exercised")
		quit(0)
		return
	var viewport := make_viewport()
	var player: Variant = load_player(viewport)
	player.set_process_internal(false)
	var volume := FileAccess.get_file_as_bytes("res://Fluid3DSmoke.lfxp")
	var plane := FileAccess.get_file_as_bytes("res://fluid-only.lfxp")
	pool("trim")
	var start := stats()
	var ready: int = pool("prewarm", [volume, 1])
	var warmed := stats()
	print("Fluid 3D prewarm: ready ", ready, " ", warmed)
	if not check(ready >= 1 and warmed.allocations == start.allocations + ready and warmed.idle == start.idle + ready,
			"prewarm allocates the package's Fluid 3D grid sets"):
		return
	if not check(pool("prewarm", [volume, 1]) == ready and stats().allocations == warmed.allocations, "prewarm again allocates nothing"):
		return
	if not await play_cycle(player, volume, "Fluid 3D"):
		return
	ready = pool("prewarm", [plane, 1])
	print("Fluid 2D prewarm: ready ", ready, " ", stats())
	if not check(ready >= 1, "prewarm allocates the package's Fluid 2D grid sets"):
		return
	if not await play_cycle(player, plane, "Fluid 2D"):
		return
	pool("trim")
	var trimmed := stats()
	if not check(trimmed.idle == 0 and trimmed.idle_bytes == 0 and trimmed.evictions > 0, "trim frees the idle grid sets"):
		return
	# Over the cap: the volume is dropped and counted, the effect still plays.
	pool("set_capacity_mib", [1])
	if not check(pool("prewarm", [volume, 1]) == 0, "prewarm stops at the cap"):
		return
	if not check(player._play_package(volume) == 0 and player._advance(1.0 / 30.0) == 0,
			"a dropped volume does not stop the effect: " + player.get_gpu_error()):
		return
	var capped := stats()
	print("Capped: ", capped)
	if not check(capped.drops == trimmed.drops + 1 and capped.live == 0, "the volume over the cap is dropped and counted"):
		return
	if not check(player.get_statistics()["counters"]["fluidDrops"]["value"] == 1, "the effect's statistics count the fluid"):
		return
	player.stop()
	pool("set_capacity_mib", [0])
	print("PASS: Godot fluid grid pool prewarm, reuse, return, trim and cap")
	quit(0)
