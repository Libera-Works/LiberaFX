extends "res://fluid_3d_light_smoke.gd"

# What the light on a Fluid 3D costs (#349, docs/design/fluid-3d-light.md): the two lit samples in the middle of their life,
# standing still, in a 1280 x 720 picture that they fill about as in the captures. Wall-clock ms per frame, vsync off:
# "unlit" the same package with the light switched off, "lit" with a light that stands still (the light grid is kept),
# "turning" with a light that turns (the grid is made again in every frame, as it is while the smoke moves).
# The milliseconds count only from a run under the measure lock.
const FRAMES := 600


func measure(turning_light: bool) -> float:
	var start := 0
	for frame in FRAMES + 120: # the first ones warm up
		if frame == 120:
			start = Time.get_ticks_usec()
		if turning_light:
			turn_sun(sun, 20.0 + frame % 90)
		player._advance(0.0)
		await process_frame
	return (Time.get_ticks_usec() - start) / 1000.0 / FRAMES


func pictures() -> void:
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	viewport.size = Vector2i(1280, 720)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	look(0.0)
	for sample: String in ["Fluid3DThickSmoke", "Fluid3DExplosion"]:
		for kind: String in ["unlit", "lit", "turning", "unlit", "lit", "turning"]:
			if not await start(sample, 60, kind != "unlit"):
				return
			turn_sun(sun, 20.0)
			print("OBS: %s %s: %.3f ms per frame" % [sample, kind, await measure(kind == "turning")])


func sides() -> bool:
	return true


func turning() -> bool:
	return true
