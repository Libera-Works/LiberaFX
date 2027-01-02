extends "res://post_process_controller_smoke.gd"

# What Distortion costs the card, and with it the second read of its buffer (#525): two views of 1920 x 1080 with the wall of the base
# test, without an effect and with the ring of direct-distortion.lfxp, each three times by turns. GPU ms of both views together.
# Run it with the plugin of before and of after: the difference between "ring" and "plain" is the module, and that of the two runs the
# read. Its milliseconds count only from a run under the measure lock.
const FRAMES := 400


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	build()
	for viewport in views:
		viewport.size = Vector2i(1920, 1080)
		RenderingServer.viewport_set_measure_render_time(viewport.get_viewport_rid(), true)
	controller = ClassDB.instantiate("LiberaPostProcessController")
	views[0].add_child(controller)
	only(1)
	for turn in 3:
		for fixture: String in ["", "direct-distortion"]:
			var player: Variant = play(fixture) if fixture != "" else null
			await frames(60) # warm up
			var total := 0.0
			for frame in FRAMES:
				await process_frame
				for viewport in views:
					total += RenderingServer.viewport_get_measured_render_time_gpu(viewport.get_viewport_rid())
			print("OBS: %s: %.4f ms of the GPU per frame" % ["ring" if player else "plain", total / FRAMES])
			expect(total > 0.0, "The card gives its times")
			if player:
				player.free()
	OS.remove_logger(ear)
	if failures == 0:
		print("PASS: the times of Distortion were taken.")
	quit(1 if failures else 0)
