extends "res://fluid_2d_gpu_smoke.gd"

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Fluid 3D in Godot (docs/design/fluid-3d.md), the same samples and frames as Unreal's
# Libera.Runtime.Spawnable.Fluid3DSamples: play, read Published, step 66 frames of 1/30 s, read again,
# check the physics and compare the totals with Unreal's run; then the volume must cover pixels.
# Stage Fluid3D*.lfxp (LiberaFx.Tests --particle-sample-fixtures <dir>) next to this script.

# Unreal 5.7 D3D12 totals after 2.2 s (density, smoke, water).
# The water moves as amounts since #484: 78643.203 at the start, and what the source pours (77204.418 before, less than at the start).
const UNREAL := {
	"Fluid3DSmoke": {"density": 913.629, "smoke": 913.629, "water": 0.0},
	"Fluid3DFire": {"density": 2999.060, "smoke": 2999.060, "water": 0.0},
	"Fluid3DWater": {"density": 82533.839, "smoke": 0.0, "water": 82533.839},
	"Fluid3DParticles": {"density": 913.629, "smoke": 913.629, "water": 0.0},
	"Fluid3DWorldField": {"density": 586.421, "smoke": 586.421, "water": 0.0},
}


func totals(fields: Dictionary) -> Dictionary:
	var w := int(fields.width)
	var h := int(fields.height)
	var cells := w * h * int(fields.depth)
	var data: PackedFloat32Array = fields.published
	var result := {"density": 0.0, "lift": 0.0, "temperature": 0.0, "max_temperature": 0.0, "smoke": 0.0,
		"water": 0.0, "height": 0.0, "max_speed": 0.0}
	for index in range(cells):
		var m := index * 4
		var heat := (cells + index) * 4
		var y := (index / w) % h
		result.density += data[m + 3]
		result.lift += data[m + 3] * data[m + 1]
		result.temperature += data[heat]
		result.max_temperature = maxf(result.max_temperature, data[heat])
		result.smoke += data[heat + 1]
		result.water += data[heat + 2]
		result.height += data[heat + 2] * (y + 0.5)
		result.max_speed = maxf(result.max_speed, Vector3(data[m], data[m + 1], data[m + 2]).length())
	return result


func near(value: float, expected: float, tolerance: float) -> bool:
	return absf(value - expected) <= tolerance * maxf(absf(expected), 1.0)


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension loads"):
			return
	var viewport := make_viewport()
	var camera := viewport.get_child(0) as Camera3D
	camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	camera.fov = 50.0
	camera.position = Vector3(0.5, 0.5, 3.0)
	camera.look_at(Vector3(0.5, 0.5, 0.5))
	var player: Variant = load_player(viewport)
	var report := []
	for sample: String in UNREAL.keys():
		if not check(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0,
				sample + " loads: " + player.get_gpu_error()):
			return
		# Play turns the player's own processing on; this test steps it by hand (like Unreal's ticks), so the
		# rendered frames awaited below must not also advance it by their real, load-dependent frame time (#188).
		player.set_process_internal(false)
		if not check(player._advance(0.0) == 0, sample + " starts: " + player.get_gpu_error()):
			return
		var first: Dictionary = player._test_read_fluid_3d()
		if not check(int(first.get("result", -1)) == 0, sample + " initial Published readback: " + str(first.get("error", ""))):
			return
		var before := totals(first)
		for frame in range(66):
			if not check(player._advance(1.0 / 30.0) == 0, sample + " advances: " + player.get_gpu_error()):
				return
			# Rendered frames deliver the asynchronous Collect downloads (World Field points arrive a few frames late).
			# The others get one every few steps, so that the GPU never has all steps as one piece of work (fluid_2d_place_smoke.gd).
			if sample == "Fluid3DWorldField" or frame % 5 == 4:
				await process_frame
		var fields: Dictionary = player._test_read_fluid_3d()
		if not check(int(fields.get("result", -1)) == 0, sample + " Published readback: " + str(fields.get("error", ""))):
			return
		var after := totals(fields)
		report.append("%s %dx%dx%d: density %.3f (lift %.3f), temperature %.3f (max %.3f), smoke %.3f, water %.3f -> %.3f (height %.3f -> %.3f), max speed %.3f" % [
			sample, fields.width, fields.height, fields.depth, after.density, after.lift, after.temperature, after.max_temperature,
			after.smoke, before.water, after.water, before.height / maxf(before.water, 1e-9), after.height / maxf(after.water, 1e-9), after.max_speed])
		print(report[-1])
		if not check(after.max_speed > 1e-3, sample + " velocity moves"):
			return
		match sample:
			"Fluid3DFire":
				if not check(after.max_temperature > 1e-2 and after.smoke > 1e-3, "Burning fuel heats the volume and makes smoke"):
					return
			"Fluid3DWater":
				if not check(before.water > 1, "The water box starts with water"):
					return
				if not check(after.water > before.water and after.water < 1.1 * before.water, "The water grows by what the source pours, and no more"):
					return
				if not check(after.height / after.water <= before.height / before.water + 1.0, "The pool rises only by what the source pours"):
					return
			_:
				if not check(after.density > 1e-3, sample + " source injects density"):
					return
				if sample == "Fluid3DSmoke" and not check(after.lift > 0, "Buoyant smoke rises (density-weighted velocity is up)"):
					return
		# Parity with Unreal (same plan and shader source; GPUs differ in float rounding). The World Field
		# sample's forces depend on when the asynchronous Collect downloads land, so it gets more room.
		var expected: Dictionary = UNREAL[sample]
		var tolerance := 0.05 if sample == "Fluid3DWorldField" else 0.02
		for key: String in ["density", "smoke", "water"]:
			if not check(near(after[key], expected[key], tolerance), "%s %s %.3f matches Unreal %.3f" % [sample, key, after[key], expected[key]]):
				return
		if sample == "Fluid3DParticles" or sample == "Fluid3DWorldField":
			# Particles: Sample Field on the volume's VolumeVelocity. WorldField: seekers pulled by the
			# smoke that Collect publishes to the World Field (Smoke:force), a few frames late.
			var particles: Dictionary = player._test_read_gpu_particles(0)
			if not check(int(particles.get("result", -1)) == 0, sample + " GPU particle readback"):
				return
			var state: PackedFloat32Array = particles.state
			var alive := 0
			var moving := 0
			var finite := true
			var bytes := state.to_byte_array()
			for index in GpuParticles.count(bytes):
				if not GpuParticles.alive(bytes, index):
					continue
				alive += 1
				var velocity := GpuParticles.velocity(bytes, index)
				finite = finite and GpuParticles.position(bytes, index).is_finite() and velocity.is_finite() and \
					is_finite(GpuParticles.age(bytes, index)) and is_finite(GpuParticles.lifetime(bytes, index))
				if velocity.length() > 1e-3:
					moving += 1
			report.append("%s particles: alive %d, moving %d" % [sample, alive, moving])
			print(report[-1])
			if not check(finite and alive > 0, sample + " particles are alive and finite"):
				return
			if not check(moving > 0, "Particles move with the sampled volume velocity" if sample == "Fluid3DParticles"
					else "Seekers accelerate towards the published smoke (Smoke:force)"):
				return
		if sample == "Fluid3DSmoke":
			var pixels: Dictionary = await capture(viewport, true)
			report.append("Fluid3DSmoke volume covers %d pixels" % pixels.colored)
			print(report[-1])
			load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), "viewport").save_png("user://fluid3d-volume.png")
			if not check(pixels.colored > 0, "The Fluid 3D volume draws"):
				return
		player.stop()
	print("PASS Fluid3D samples (Godot)")
	quit(0)
