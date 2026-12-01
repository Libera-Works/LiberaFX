extends SceneTree

# Test-hook-only isolated fixture. It does not use a Scene node or export a RID.
func _initialize() -> void:
	run.call_deferred()

func run() -> void:
	var path := OS.get_environment("LIBERAFX_CPU_RIBBON_FIXTURE")
	if path.is_empty() or not path.is_absolute_path() or not FileAccess.file_exists(path):
		push_error("An absolute LIBERAFX_CPU_RIBBON_FIXTURE file is required.")
		quit(1)
		return
	if not ClassDB.class_exists("LibraCpuRibbonOffscreenFixture"):
		push_error("The private Godot test hook is not built.")
		quit(1)
		return
	var fixture = ClassDB.instantiate("LibraCpuRibbonOffscreenFixture")
	if not fixture.pixels().is_empty() or fixture.finish():
		push_error("Unstarted fixture admitted drawing or retirement.")
		quit(1)
		return
	if fixture.start(PackedByteArray([0])):
		push_error("Malformed CPU Ribbon fixture was accepted.")
		quit(1)
		return
	var bytes := FileAccess.get_file_as_bytes(path)
	if not fixture.start(bytes) or fixture.start(bytes):
		push_error("Fixture start failed or duplicate start was admitted.")
		# Failed start can already own native work: keep the isolated process
		# alive rather than pretending unknown GPU work has retired.
		return
	var visible := true
	for generation in 2:
		var frames := [PackedByteArray(), PackedByteArray()]
		for frame in 60:
			await process_frame
			for frame_index in 2:
				if frames[frame_index].is_empty():
					frames[frame_index] = fixture.pixels_for_frame(frame_index)
			if not frames[0].is_empty() and not frames[1].is_empty():
				break
		for pixels in frames:
			if pixels.size() != 64 * 64 * 4:
				push_error("Exclusive CPU Ribbon viewport produced no complete readback.")
				if fixture.finish():
					quit(1)
				return
			var frame_visible := false
			for index in range(0, pixels.size(), 4):
				if pixels[index] > 32 or pixels[index + 1] > 32 or pixels[index + 2] > 32:
					frame_visible = true
					break
			visible = visible and frame_visible
		if generation == 0:
			# Both slots are occupied; backpressure must not advance playback.
			if fixture.advance_frame(0, 2.0 / 60.0, 1.0 / 60.0) != 4:
				push_error("A full CPU Ribbon slot did not reject advance.")
				return
			for step in 4:
				if fixture.retire_frame(0) != 0:
					push_error("CPU Ribbon frame did not retire after detach and drain.")
					return
				if fixture.advance_frame(0, (step + 2.0) / 60.0, 1.0 / 60.0) != 0:
					push_error("CPU Ribbon bounded playback advance failed.")
					return
				var advanced_pixels := PackedByteArray()
				for wait_frame in 60:
					await process_frame
					advanced_pixels = fixture.pixels_for_frame(0)
					if not advanced_pixels.is_empty():
						break
				if advanced_pixels.size() != 64 * 64 * 4:
					push_error("Reused CPU Ribbon frame produced no complete readback.")
					return
				var advanced_visible := false
				for index in range(0, advanced_pixels.size(), 4):
					if advanced_pixels[index] > 32 or advanced_pixels[index + 1] > 32 or advanced_pixels[index + 2] > 32:
						advanced_visible = true
						break
				if not advanced_visible:
					push_error("Reused CPU Ribbon frame produced no visible pixels.")
					return
			if not fixture.restart() or fixture.restart():
				push_error("Private reset failed or accepted a second concurrent replacement.")
				return
		else:
			# One real detach/drain retires the older generation as well as
			# this slot. A further reset must then retain this generation while
			# admitting a distinct replacement.
			if fixture.retire_frame(0) != 0 or not fixture.restart():
				push_error("A drained predecessor prevented another private reset.")
				return
			var replacement_frames := [PackedByteArray(), PackedByteArray()]
			for wait_frame in 60:
				await process_frame
				for frame_index in 2:
					if replacement_frames[frame_index].is_empty():
						replacement_frames[frame_index] = fixture.pixels_for_frame(frame_index)
				if not replacement_frames[0].is_empty() and not replacement_frames[1].is_empty():
					break
			for pixels in replacement_frames:
				if pixels.size() != 64 * 64 * 4:
					push_error("Repeated reset produced no complete readback.")
					return
				var frame_visible := false
				for index in range(0, pixels.size(), 4):
					if pixels[index] > 32 or pixels[index + 1] > 32 or pixels[index + 2] > 32:
						frame_visible = true
						break
				if not frame_visible:
					push_error("Repeated reset produced no visible pixels.")
					return
	var retired: bool
	if OS.get_environment("LIBERAFX_CPU_RIBBON_FORCE") == "1":
		retired = fixture.finish_force()
	else:
		retired = fixture.finish()
	if not retired:
		push_error("Final global GPU drain failed; isolated process remains quarantined.")
		return
	if not visible:
		push_error("CPU Ribbon pixels were empty.")
		quit(1)
		return
	if not fixture.pixels().is_empty() or fixture.finish():
		push_error("Retired fixture remained accessible or retired twice.")
		quit(1)
		return
	if not fixture.start(bytes):
		push_error("A new private fixture could not start after retirement.")
		return
	if not fixture.finish_force():
		push_error("The replacement fixture did not drain; isolated process remains quarantined.")
		return
	print("Private CPU Ribbon offscreen fixture, draw and retirement passed.")
	quit(0)
