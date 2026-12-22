extends SceneTree

# #326: how long Godot needs for a particle interpreter: text to SPIR-V, the shader, the pipeline, and the same pipeline again (what
# the driver keeps on disk). Arguments: <repeats> <name>=<shader text file>...  Started by Measure-ProjectShader.py.


func _initialize() -> void:
	var device := RenderingServer.create_local_rendering_device()
	if device == null:
		push_error("A RenderingDevice is needed")
		quit(1)
		return
	var words := OS.get_cmdline_user_args()
	for turn in int(words[0]):
		for word in words.slice(1):
			var source := RDShaderSource.new()
			# A text that no driver has seen: without this only the first run of a machine would be measured.
			var unseen := "void main()\n{\n    if (pc.TraceCount == %du) return;" % (4000000000 + (Time.get_ticks_usec() + OS.get_process_id() * 7919) % 200000000)
			var text := FileAccess.get_file_as_string(word.get_slice("=", 1))
			source.source_compute = text.replace("void main()\n{", unseen)
			if source.source_compute == text:
				push_error("main was not found")
				quit(1)
				return
			var times := [Time.get_ticks_usec()]
			var spirv := device.shader_compile_spirv_from_source(source)
			times.append(Time.get_ticks_usec())
			if not spirv.compile_error_compute.is_empty():
				push_error(spirv.compile_error_compute)
				quit(1)
				return
			var shader := device.shader_create_from_spirv(spirv)
			times.append(Time.get_ticks_usec())
			var pipeline := device.compute_pipeline_create(shader)
			times.append(Time.get_ticks_usec())
			device.free_rid(pipeline)
			device.free_rid(shader)
			shader = device.shader_create_from_spirv(spirv)
			var again := Time.get_ticks_usec()
			pipeline = device.compute_pipeline_create(shader)
			times.append(Time.get_ticks_usec())
			print("COMPILE|%s|%d|%.1f|%.1f|%.1f|%.1f|%d" % [word.get_slice("=", 0), turn, (times[1] - times[0]) / 1000.0, (times[2] - times[1]) / 1000.0,
				(times[3] - times[2]) / 1000.0, (times[4] - again) / 1000.0, spirv.bytecode_compute.size()])
			device.free_rid(pipeline)
			device.free_rid(shader)
	device.free()
	quit(0)
