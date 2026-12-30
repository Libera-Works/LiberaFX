extends "res://fluid_2d_gpu_smoke.gd"

# #484, #498: water in a closed tank that rocks, side view and 3D: its amount stays, and it does not turn into haze. Unreal
# (Libera.Runtime.Spawnable.FluidWaterAmount) and Unity (LiberaFluidWaterAmountVerification) check the same packages and numbers.
# Stage RockingWater.lfxp and RockingTank.lfxp (LiberaFx.Tests --particle-sample-fixtures <dir>).
# LIBERAFX_WATER_SECONDS: another time than 6 s, to measure how far rounding drifts.


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	var player: Variant = load_player(viewport)
	var wanted := OS.get_environment("LIBERAFX_WATER_SECONDS")
	var seconds := int(wanted) if wanted.is_valid_int() else 6
	for sample: String in ["RockingWater", "RockingTank"]:
		if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, sample + " loads: " + player.get_gpu_error()):
			return
		player.set_process_internal(false)
		if not check(player._advance(0.0) == 0, sample + " starts: " + player.get_gpu_error()):
			return
		var before := water(player, sample)
		if before.is_empty():
			return
		var speed := 0.0
		for second in seconds:
			for frame in 60:
				if not check(player._advance(1.0 / 60.0) == 0, sample + " advances: " + player.get_gpu_error()):
					return
				if frame % 5 == 4: # not all steps in one frame: see fluid_2d_place_smoke.gd
					await process_frame
			var now := water(player, sample)
			if now.is_empty():
				return
			speed = maxf(speed, now.speed)
			print("%s %d s: %.6f of %.6f cells of water (%.4f parts of a million), edge %.2f cells per column, fullest %.4f, %.2f m/s" % [
				sample, second + 1, now.amount, before.amount, (now.amount / before.amount - 1.0) * 1000000.0, now.edge, now.fullest, now.speed])
			if not check(absf(now.amount - before.amount) < 0.0001 * before.amount, sample + " keeps its water"):
				return
			if not check(now.edge < 4.0 and now.fullest > 0.95, sample + " keeps a clear surface"):
				return
		if not check(speed > 0.3, sample + " rocks"):
			return
		player.stop()
	print("PASS fluid water amount")
	quit(0)


func water(player: Variant, sample: String) -> Dictionary:
	var flat := sample == "RockingWater"
	var fields: Dictionary = player._test_read_fluid_fields() if flat else player._test_read_fluid_3d()
	if not check(int(fields.get("result", -1)) == 0, sample + " readback: " + str(fields.get("error", ""))):
		return {}
	var width := int(fields.width)
	var height := int(fields.height)
	var depth := 1 if flat else int(fields.depth)
	var cells := width * height * depth
	# 2D: the fraction is w of the dye. 3D: z of the second half of the published numbers.
	var data: PackedFloat32Array = fields.dye if flat else fields.published
	var motion: PackedFloat32Array = fields.velocity if flat else fields.published
	var start := 3 if flat else cells * 4 + 2
	var result := {"amount": 0.0, "edge": 0.0, "fullest": 0.0, "speed": 0.0}
	for cell in cells:
		var fraction := data[start + cell * 4]
		result.amount += fraction
		result.fullest = maxf(result.fullest, fraction)
		if fraction > 0.05 and fraction < 0.95:
			result.edge += 1.0 / (width * depth)
		result.speed = maxf(result.speed, Vector2(motion[cell * 4], motion[cell * 4 + 1]).length())
	return result
