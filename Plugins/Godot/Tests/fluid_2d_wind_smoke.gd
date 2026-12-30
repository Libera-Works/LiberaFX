extends "res://fluid_2d_gpu_smoke.gd"

# Pushing Fields on a Fluid 2D (world-layers.md §4.6), same expectations as Unreal's
# Libera.Runtime.Spawnable.FluidWind and Unity's LiberaFluidWindVerification: FluidWind (smoke whose
# Pushing Field reads Air, where Breeze blows +X) leans right; StillSmoke rises straight up.
# Stage StillSmoke.lfxp and FluidWind.lfxp (LiberaFx.Tests --particle-sample-fixtures <dir>).


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	var player: Variant = load_player(viewport)
	player.set_process_internal(false)
	var results := {}
	for sample: String in ["StillSmoke", "FluidWind"]:
		if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, sample + " loads: " + player.get_gpu_error()):
			return
		for frame in range(120):
			if not check(player._advance(1.0 / 60.0) == 0, sample + " advances: " + player.get_gpu_error()):
				return
			await process_frame # a frame for each step: see fluid_2d_place_smoke.gd
		var fields: Dictionary = player._test_read_fluid_fields()
		if not check(fields.get("result", -1) == 0, sample + " fields readable"):
			return
		var width := 128
		var cells: int = fields.dye.size() / 4
		var density := 0.0
		var weighted := 0.0
		var velocity := 0.0
		for cell in range(cells):
			var d := maxf(fields.dye[cell * 4 + 3], 0.0)
			density += d
			weighted += d * ((float(cell % width) + .5) / width - .5)
			velocity += fields.velocity[cell * 4]
		results[sample] = {"density": density, "centroid": weighted / maxf(density, 1e-9), "velocity": velocity / cells}
		# #191: the World Field buffer starts at the frame's size (it used to be a fixed 4 MiB); none without pushing Fields.
		var words := int(fields.get("world_field_words", -1))
		var capacity := int(fields.get("world_field_capacity", -1))
		print("%s World Fields: %d words in a %d-word buffer" % [sample, words, capacity])
		if sample == "StillSmoke" and not check(words == 0 and capacity == 0, "StillSmoke has no World Field buffer"):
			return
		if sample == "FluidWind" and not check(words > 0 and capacity == words and capacity * 4 < 65536,
				"FluidWind's World Field buffer is the frame's size, not 4 MiB (%d words for %d)" % [capacity, words]):
			return
		player.stop()
	print("Fluid wind: ", results)
	var still: Dictionary = results.StillSmoke
	var windy: Dictionary = results.FluidWind
	if not check(still.density > .001 and windy.density > .001, "Both smokes have density"):
		return
	if not check(absf(still.centroid) < .02 and absf(still.velocity) < .02, "Still smoke rises straight up"):
		return
	if not check(windy.velocity > still.velocity + .05, "The Breeze Field pushes the air along +X"):
		return
	if not check(windy.centroid > still.centroid + .03, "The wind carries the smoke to the right"):
		return
	print("PASS Fluid2D pushing Fields (fluid wind)")
	quit(0)
