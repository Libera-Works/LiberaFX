extends SceneTree

# Test-only direct dispatch of unconnected GLSL prototypes. The chain uses a
# synthetic particle receipt; this does not exercise playback or rendering.
var device: RenderingDevice
var shaders: Array[RID] = []
var pipelines: Array[RID] = []
var sets: Array[RID] = []
var buffers: Array[RID] = []
var failures := 0

func _initialize() -> void:
	run.call_deferred()

func check(value: bool, message: String) -> void:
	if not value:
		failures += 1
		push_error(message)

func run() -> void:
	device = RenderingServer.create_local_rendering_device()
	if device == null:
		push_error("A local RenderingDevice is required")
		quit(1)
		return
	var text := FileAccess.get_file_as_string("res://LgpkTopologyPrepare.glsl.inc")
	if not text.begins_with("R\"TOPOLOGY(") or not text.strip_edges().ends_with(")TOPOLOGY\""):
		check(false, "Missing or malformed topology shader")
		finish()
		return
	text = text.replace("R\"TOPOLOGY(", "").replace(")TOPOLOGY\"", "").strip_edges()
	for name in ["CLEAR", "SCAN", "RESERVE", "PLAN", "SEAL"]:
		var source := RDShaderSource.new()
		source.source_compute = text.replace("#version 450", "#version 450\n#define LIBRA_TOPOLOGY_" + name)
		var spirv := device.shader_compile_spirv_from_source(source)
		if spirv == null or not spirv.compile_error_compute.is_empty():
			check(false, "Topology " + name + " shader compilation failed")
			finish()
			return
		var shader := device.shader_create_from_spirv(spirv)
		var pipeline := device.compute_pipeline_create(shader)
		shaders.append(shader)
		pipelines.append(pipeline)
		if not shader.is_valid() or not pipeline.is_valid():
			check(false, "Topology pipeline creation failed: " + name)
			finish()
			return

	var particles := bytes(130 * 80)
	for slot in [128, 0, 64]:
		particles.encode_u32(slot * 80 + 68, 1)
	for data in [particles, bytes(130 * 4), bytes(130 * 4), bytes(3 * 4), bytes(130 * 8), bytes(32)]:
		var rid := device.storage_buffer_create(data.size(), data)
		buffers.append(rid)
		if not rid.is_valid():
			check(false, "Topology buffer creation failed")
			finish()
			return
	for shader in shaders:
		var bindings: Array[RDUniform] = []
		for i in buffers.size():
			var uniform := RDUniform.new()
			uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
			uniform.binding = i
			uniform.add_id(buffers[i])
			bindings.append(uniform)
		var uniform_set := device.uniform_set_create(bindings, shader, 0)
		sets.append(uniform_set)
		if not uniform_set.is_valid():
			check(false, "Topology uniform set creation failed")
			finish()
			return

	var state := bytes(32)
	state.encode_u32(4, 9)
	state.encode_u32(12, 0xfffffffe)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch(130, 127, 130, 3, true)
	state = device.buffer_get_data(buffers[5])
	var ids := device.buffer_get_data(buffers[4])
	var actual_particles := device.buffer_get_data(buffers[0])
	check(actual_particles == particles, "Preparation changed particle bytes")
	check(state.decode_u32(0) == 1 and state.decode_u32(28) == 127, "Ready and live-slot filtering")
	check(state.decode_u32(12) == 0xfffffffe and state.decode_u32(16) == 0, "Committed counter changed")
	var ordinal: int = 0xfffffffe
	for j in 130:
		var slot: int = (127 + j) % 130
		var live: bool = slot == 128 or slot == 0 or slot == 64
		check(actual_particles.decode_u32(slot * 80 + 68) == (1 if live else 0), "Particle changed")
		if live:
			check(ids.decode_u32(j * 8) == 0 and ids.decode_u32(j * 8 + 4) == 0, "Live ID")
		else:
			ordinal += 1
			check(ids.decode_u32(j * 8) == (ordinal & 0xffffffff) and
				ids.decode_u32(j * 8 + 4) == (ordinal >> 32), "Circular prefix ID")
	check(state.decode_u32(20) == (ordinal & 0xffffffff) and
		state.decode_u32(24) == (ordinal >> 32), "Proposed last ID")

	state = bytes(32)
	state.encode_u32(4, 9)
	state.encode_u32(12, 0xffffffff)
	state.encode_u32(16, 0x7fffffff)
	state.encode_u32(20, 123)
	state.encode_u32(24, 456)
	var sentinel := bytes(130 * 8)
	for j in 130:
		sentinel.encode_u32(j * 8, 77)
		sentinel.encode_u32(j * 8 + 4, 88)
	device.buffer_update(buffers[4], 0, sentinel.size(), sentinel)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch(130, 127, 130, 3, true)
	state = device.buffer_get_data(buffers[5])
	ids = device.buffer_get_data(buffers[4])
	check((state.decode_u32(0) & 2) != 0 and state.decode_u32(20) == 123 and
		state.decode_u32(24) == 456, "Overflow must not commit proposal")
	check(ids == sentinel, "Overflow must not publish planned IDs")

	state = bytes(32)
	state.encode_u32(4, 9)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch(130, 127, 130, 1, false)
	check((device.buffer_get_data(buffers[5]).decode_u32(0) & 2) != 0, "Missing scan group")

	state = bytes(32)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch(130, 127, 130, 3, false)
	check((device.buffer_get_data(buffers[5]).decode_u32(0) & 2) != 0, "Zero scope")

	state = bytes(32)
	state.encode_u32(4, 9)
	state.encode_u32(12, 0xfffffffe)
	state.encode_u32(16, 0x7fffffff)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch(130, 127, 1, 1, true)
	state = device.buffer_get_data(buffers[5])
	ids = device.buffer_get_data(buffers[4])
	check(state.decode_u32(0) == 1 and state.decode_u32(20) == 0xffffffff and
		state.decode_u32(24) == 0x7fffffff and ids.decode_u32(0) == 0xffffffff and
		ids.decode_u32(4) == 0x7fffffff, "Last signed 64-bit ID")

	state = bytes(32)
	state.encode_u32(4, 10)
	state.encode_u32(12, 5)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch(130, 127, 0, 0, false)
	state = device.buffer_get_data(buffers[5])
	check(state.decode_u32(0) == 1 and state.decode_u32(28) == 0 and
		state.decode_u32(20) == 5 and state.decode_u32(12) == 5, "Empty range")

	state = bytes(32)
	state.encode_u32(4, 9)
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch_custom(130, 127, 130, [1, 3, 1, 0, 0])
	check(device.buffer_get_data(buffers[5]).decode_u32(0) == 8, "Reserve must not publish Ready")
	# In a fresh invocation, Plan also leaves Planning until Seal.
	device.buffer_update(buffers[5], 0, 32, state)
	dispatch_custom(130, 127, 130, [1, 3, 1, 3, 0])
	check(device.buffer_get_data(buffers[5]).decode_u32(0) == 8, "Plan without Seal must not publish Ready")

	for first_groups in [3, 1]:
		state = bytes(32)
		state.encode_u32(4, 9)
		state.encode_u32(12, 17)
		device.buffer_update(buffers[5], 0, 32, state)
		dispatch_custom(130, 127, 130, [1, 3, 1, first_groups, 1], 3)
		state = device.buffer_get_data(buffers[5])
		ids = device.buffer_get_data(buffers[4])
		check(state.decode_u32(0) != 1 and (state.decode_u32(0) & 2) != 0,
			"Duplicate plan must fail even after Seal")
		check(state.decode_u32(12) == 17 and state.decode_u32(16) == 0 and
			state.decode_u32(20) == 144 and state.decode_u32(24) == 0 and
			state.decode_u32(28) == 127, "Duplicate plan changed counters")
		check(device.buffer_get_data(buffers[0]) == particles, "Duplicate plan changed particles")
		if first_groups == 3:
			ordinal = 17
			for j in 130:
				var slot: int = (127 + j) % 130
				var live: bool = slot == 128 or slot == 0 or slot == 64
				if not live: ordinal += 1
				var expected: int = 0 if live else ordinal
				check(ids.decode_u32(j * 8) == expected and ids.decode_u32(j * 8 + 4) == 0,
					"Duplicate plan rewrote first plan")

	for test in [
		["missing plan group", 0, 1, 3, 1, 1, 1, 130],
		["missing plan", 0, 1, 3, 1, 0, 1, 130],
		["excess scan group", 0, 1, 4, 1, 3, 1, 130],
		["excess plan group", 0, 1, 3, 1, 4, 1, 130],
		["excess clear group", 0, 2, 3, 1, 3, 1, 130],
		["excess reserve group", 0, 1, 3, 2, 3, 1, 130],
		["excess seal group", 0, 1, 3, 1, 3, 2, 130],
		["stale ready", 1, 1, 3, 1, 3, 1, 130],
		["missing clear", 0, 0, 3, 1, 3, 1, 130],
		["invalid count", 0, 1, 3, 1, 3, 1, 131],
		["zero capacity", 0, 1, 3, 1, 3, 1, 130, 0, 127],
		["short particle buffer", 0, 1, 3, 1, 3, 1, 130, 131, 127],
		["invalid start", 0, 1, 3, 1, 3, 1, 130, 130, 130]]:
		state = bytes(32)
		state.encode_u32(0, test[1])
		state.encode_u32(4, 9)
		state.encode_u32(12, 17)
		state.encode_u32(20, 123)
		state.encode_u32(24, 456)
		device.buffer_update(buffers[5], 0, 32, state)
		dispatch_custom(test[8] if test.size() > 8 else 130,
			test[9] if test.size() > 9 else 127, test[7],
			[test[2], test[3], test[4], test[5], test[6]])
		state = device.buffer_get_data(buffers[5])
		check(state.decode_u32(0) != 1 and (state.decode_u32(0) & 2) != 0,
			test[0] + " must fail closed")
		check(state.decode_u32(12) == 17 and state.decode_u32(16) == 0,
			test[0] + " changed committed counter")
		if test[0] in ["stale ready", "missing clear", "invalid count",
				"zero capacity", "short particle buffer", "invalid start"]:
			check(state.decode_u32(20) == 123 and state.decode_u32(24) == 456,
				test[0] + " changed proposal before reserve")
		check(device.buffer_get_data(buffers[0]) == particles, test[0] + " changed particles")
	test_candidate()
	test_publisher()
	test_chain()
	test_particle_stage()
	finish()

func bytes(size: int) -> PackedByteArray:
	var result := PackedByteArray()
	result.resize(size)
	result.fill(0)
	return result

func dispatch(capacity: int, start: int, count: int, scan_groups: int, do_plan: bool) -> void:
	dispatch_custom(capacity, start, count, [1, scan_groups, 1, scan_groups if do_plan else 0, 1])

func dispatch_custom(capacity: int, start: int, count: int, pass_groups: Array, duplicate_plan_groups: int = 0) -> void:
	var push := bytes(16)
	push.encode_u32(0, capacity)
	push.encode_u32(4, start)
	push.encode_u32(8, count)
	var list := device.compute_list_begin()
	for pass_index in [0, 1, 2, 3, 4]:
		var groups: int = pass_groups[pass_index]
		if groups == 0: continue
		device.compute_list_bind_compute_pipeline(list, pipelines[pass_index])
		device.compute_list_bind_uniform_set(list, sets[pass_index], 0)
		device.compute_list_set_push_constant(list, push, push.size())
		device.compute_list_dispatch(list, groups, 1, 1)
		device.compute_list_add_barrier(list)
		if pass_index == 3 and duplicate_plan_groups > 0:
			device.compute_list_dispatch(list, duplicate_plan_groups, 1, 1)
			device.compute_list_add_barrier(list)
	device.compute_list_end()
	device.submit()
	device.sync() # Test-only synchronous readback; not a runtime policy.

func test_candidate() -> void:
	var text := FileAccess.get_file_as_string("res://LgpkTopologyCommitCandidate.glsl.inc")
	if not text.begins_with("R\"TOPOLOGY(") or not text.strip_edges().ends_with(")TOPOLOGY\""):
		check(false, "Missing candidate shader")
		return
	var source := RDShaderSource.new()
	source.source_compute = text.replace("R\"TOPOLOGY(", "").replace(")TOPOLOGY\"", "").strip_edges()
	var spirv := device.shader_compile_spirv_from_source(source)
	if spirv == null or not spirv.compile_error_compute.is_empty():
		check(false, "Candidate shader compilation failed")
		return
	var shader := device.shader_create_from_spirv(spirv)
	var pipeline := device.compute_pipeline_create(shader)
	shaders.append(shader)
	pipelines.append(pipeline)
	if not shader.is_valid() or not pipeline.is_valid():
		check(false, "Candidate pipeline creation failed")
		return
	var ps := bytes(4 * 80)
	ps.encode_u32(80 + 68, 1)
	var flags := bytes(12)
	flags.encode_u32(0, 1)
	flags.encode_u32(4, 1)
	var ids := bytes(24)
	ids.encode_u32(0, 0xffffffff)
	ids.encode_u32(12, 1)
	var prep := bytes(32)
	for pair in [[0, 1], [4, 9], [12, 0xfffffffe], [24, 1], [28, 2]]:
		prep.encode_u32(pair[0], pair[1])
	var old := bytes(32)
	for pair in [[0, 20], [8, 7], [16, 22], [24, 23]]:
		old.encode_u32(pair[0], pair[1])
	var sentinel := bytes(32)
	for i in 4: sentinel.encode_u32(i * 8, 99)
	var local_buffers: Array[RID] = []
	var ticket := bytes(28)
	for pair in [[0, 2], [4, 9], [12, 0xfffffffe], [20, 123]]:
		ticket.encode_u32(pair[0], pair[1])
	for data in [ps, flags, ids, prep, old, sentinel, bytes(36), ticket]:
		var rid := device.storage_buffer_create(data.size(), data)
		buffers.append(rid)
		local_buffers.append(rid)
		if not rid.is_valid():
			check(false, "Candidate buffer creation failed")
			return
	var bindings: Array[RDUniform] = []
	for i in local_buffers.size():
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		uniform.binding = i
		uniform.add_id(local_buffers[i])
		bindings.append(uniform)
	var uniform_set := device.uniform_set_create(bindings, shader, 0)
	sets.append(uniform_set)
	if not uniform_set.is_valid():
		check(false, "Candidate uniform set creation failed")
		return
	for name in ["normal", "bad plan", "unsealed", "overflow", "overdispatch", "duplicate",
			"ticket mismatch", "zero nonce", "changed liveness", "missing live id",
			"live id after last", "bad flag", "live planned id", "bad count",
			"bad proposed last", "zero scope", "ticket scope", "zero generation",
			"terminal generation", "stale ready", "last signed id", "empty"]:
		var input_ps := ps.duplicate()
		var input_flags := flags.duplicate()
		var input_ids := ids.duplicate()
		var input_prep := prep.duplicate()
		var input_old := old.duplicate()
		var initial_state := bytes(36)
		var count := 3
		if name == "bad plan": input_ids.encode_u32(8, 1)
		if name == "unsealed": input_prep.encode_u32(0, 8)
		if name == "changed liveness": input_ps.encode_u32(3 * 80 + 68, 1)
		if name == "missing live id": input_old.encode_u32(8, 0)
		if name == "live id after last": input_old.encode_u32(12, 1)
		if name == "bad flag": input_flags.encode_u32(0, 2)
		if name == "live planned id": input_ids.encode_u32(16, 1)
		if name == "bad count": input_prep.encode_u32(28, 1)
		if name == "bad proposed last": input_prep.encode_u32(20, 1)
		if name == "zero scope": input_prep.encode_u32(4, 0)
		if name == "stale ready": initial_state.encode_u32(0, 1)
		if name == "overflow":
			input_prep.encode_u32(12, 0xffffffff)
			input_prep.encode_u32(16, 0x7fffffff)
		if name == "last signed id":
			count = 1
			input_prep.encode_u32(16, 0x7fffffff)
			input_prep.encode_u32(20, 0xffffffff)
			input_prep.encode_u32(24, 0x7fffffff)
			input_prep.encode_u32(28, 1)
			input_ids.encode_u32(4, 0x7fffffff)
		if name == "empty":
			count = 0
			input_prep.encode_u32(12, 0xffffffff)
			input_prep.encode_u32(16, 0x7fffffff)
			input_prep.encode_u32(20, 0xffffffff)
			input_prep.encode_u32(24, 0x7fffffff)
			input_prep.encode_u32(28, 0)
		var input_ticket := ticket.duplicate()
		input_ticket.encode_u32(4, input_prep.decode_u32(4))
		input_ticket.encode_u32(12, input_prep.decode_u32(12))
		input_ticket.encode_u32(16, input_prep.decode_u32(16))
		if name == "ticket mismatch": input_ticket.encode_u32(12, 10)
		if name == "ticket scope": input_ticket.encode_u32(4, 10)
		if name == "zero nonce": input_ticket.encode_u32(20, 0)
		if name == "zero generation": input_ticket.encode_u32(0, 0)
		if name == "terminal generation": input_ticket.encode_u32(0, 0xfffffffe)
		device.buffer_update(local_buffers[0], 0, 320, input_ps)
		device.buffer_update(local_buffers[1], 0, 12, input_flags)
		device.buffer_update(local_buffers[7], 0, 28, input_ticket)
		device.buffer_update(local_buffers[2], 0, 24, input_ids)
		device.buffer_update(local_buffers[3], 0, 32, input_prep)
		device.buffer_update(local_buffers[4], 0, 32, input_old)
		device.buffer_update(local_buffers[5], 0, 32, sentinel)
		device.buffer_update(local_buffers[6], 0, 36, initial_state)
		var push := bytes(16)
		push.encode_u32(0, 4)
		push.encode_u32(4, 3)
		push.encode_u32(8, count)
		var list := device.compute_list_begin()
		device.compute_list_bind_compute_pipeline(list, pipeline)
		device.compute_list_bind_uniform_set(list, uniform_set, 0)
		device.compute_list_set_push_constant(list, push, push.size())
		device.compute_list_dispatch(list, 2 if name == "overdispatch" else 1, 1, 1)
		if name == "duplicate":
			device.compute_list_add_barrier(list)
			device.compute_list_dispatch(list, 1, 1, 1)
		device.compute_list_end()
		device.submit()
		device.sync()
		var result := device.buffer_get_data(local_buffers[6])
		var output := device.buffer_get_data(local_buffers[5])
		check(device.buffer_get_data(local_buffers[0]) == input_ps and device.buffer_get_data(local_buffers[4]) == input_old,
			name + ": active snapshot changed")
		if name == "normal":
			check(result.decode_u32(0) == 1 and result.decode_u32(4) == 9 and
				result.decode_u32(12) == 0 and result.decode_u32(16) == 1 and result.decode_u32(20) == 2 and
				result.decode_u32(24) == 2 and result.decode_u32(28) == 123,
				"Candidate metadata")
			check(output.decode_u32(24) == 0xffffffff and output.decode_u32(0) == 0 and
				output.decode_u32(4) == 1 and output.decode_u32(8) == 7 and
				output.decode_u32(16) == 22, "Candidate circular range and carry")
		elif name == "last signed id":
			check(result.decode_u32(0) == 1 and result.decode_u32(12) == 0xffffffff and
				result.decode_u32(16) == 0x7fffffff and result.decode_u32(20) == 1 and
				output.decode_u32(24) == 0xffffffff and output.decode_u32(28) == 0x7fffffff,
				"Final signed 64-bit birth ID")
		elif name == "empty":
			check(result.decode_u32(0) == 1 and result.decode_u32(12) == 0xffffffff and
				result.decode_u32(16) == 0x7fffffff and result.decode_u32(20) == 0 and
				output == input_old, "Empty candidate preserves snapshot")
		else:
			check((result.decode_u32(0) & 2) != 0, name + ": must fail")
			if name != "overdispatch" and name != "duplicate":
				check(output == sentinel, name + ": invalid input wrote candidate")

func test_publisher() -> void:
	var text := FileAccess.get_file_as_string("res://LgpkTopologyPublishPrototype.glsl.inc")
	if not text.begins_with("R\"TOPOLOGY(") or not text.strip_edges().ends_with(")TOPOLOGY\""):
		check(false, "Missing publish shader")
		return
	var source := RDShaderSource.new()
	source.source_compute = text.replace("R\"TOPOLOGY(", "").replace(")TOPOLOGY\"", "").strip_edges()
	var spirv := device.shader_compile_spirv_from_source(source)
	if spirv == null or not spirv.compile_error_compute.is_empty():
		check(false, "Publish shader compilation failed")
		return
	var shader := device.shader_create_from_spirv(spirv)
	var pipeline := device.compute_pipeline_create(shader)
	shaders.append(shader)
	pipelines.append(pipeline)
	if not shader.is_valid() or not pipeline.is_valid():
		check(false, "Publish pipeline creation failed")
		return
	var local_buffers: Array[RID] = []
	for size in [64, 36, 36, 4, 4]:
		var rid := device.storage_buffer_create(size, bytes(size))
		buffers.append(rid)
		local_buffers.append(rid)
		if not rid.is_valid():
			check(false, "Publish buffer creation failed")
			return
	var bindings: Array[RDUniform] = []
	for i in local_buffers.size():
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		uniform.binding = i
		uniform.add_id(local_buffers[i])
		bindings.append(uniform)
	var uniform_set := device.uniform_set_create(bindings, shader, 0)
	sets.append(uniform_set)
	if not uniform_set.is_valid():
		check(false, "Publish uniform set creation failed")
		return
	for name in ["normal", "extra", "duplicate", "stale", "two generations old",
			"partial", "nonce", "descriptor", "overflow", "exhausted"]:
		var d := bytes(64)
		var id := bytes(36)
		for pair in [[0, 2], [4, 9], [12, 0xfffffffe], [20, 7],
				[32, 5], [36, 9], [48, 1], [52, 123], [60, 2]]:
			d.encode_u32(pair[0], pair[1])
		for pair in [[0, 1], [4, 9], [16, 1], [20, 2], [24, 2], [28, 123]]:
			id.encode_u32(pair[0], pair[1])
		var p := id.duplicate()
		var selected := 2
		var want_selector := 5
		var want_report := 1
		if name == "stale":
			selected = 5
			want_selector = 5
			want_report = 3
		if name == "two generations old":
			# Synthetic classification fixture, not permission to recycle
			# a descriptor while any real producer or reader is in flight.
			d.encode_u32(0, 6)
			selected = 6
			want_selector = 6
			want_report = 2
		if name == "partial":
			p.encode_u32(0, 2)
			want_selector = 2
			want_report = 2
		if name == "nonce":
			p.encode_u32(28, 124)
			want_selector = 2
			want_report = 2
		if name == "descriptor":
			d.encode_u32(32, 7)
			want_selector = 2
			want_report = 2
		if name == "overflow":
			d.encode_u32(12, 0xffffffff)
			d.encode_u32(16, 0x7fffffff)
			want_selector = 2
			want_report = 2
		if name == "exhausted":
			id.encode_u32(24, 0xfffffffe)
			p.encode_u32(24, 0xfffffffe)
			selected = 0xfffffffe
			want_selector = selected
			want_report = 4
		var selector := bytes(4)
		selector.encode_u32(0, selected)
		for i in 5:
			var data: PackedByteArray = [d, id, p, selector, bytes(4)][i]
			device.buffer_update(local_buffers[i], 0, data.size(), data)
		var list := device.compute_list_begin()
		device.compute_list_bind_compute_pipeline(list, pipeline)
		device.compute_list_bind_uniform_set(list, uniform_set, 0)
		device.compute_list_dispatch(list, 2 if name == "extra" else 1, 1, 1)
		if name == "duplicate":
			device.compute_list_add_barrier(list)
			device.compute_list_dispatch(list, 1, 1, 1)
		device.compute_list_end()
		device.submit()
		device.sync()
		check(device.buffer_get_data(local_buffers[3]).decode_u32(0) == want_selector and
			device.buffer_get_data(local_buffers[4]).decode_u32(0) == want_report,
			name + ": selector/report")
		check(device.buffer_get_data(local_buffers[0]) == d, name + ": descriptor changed")

func test_chain() -> void:
	# Uses actual prepare/candidate output on one local queue, with a synthetic
	# particle receipt and descriptor. This is not particle staging or playback.
	if shaders.size() != 7 or pipelines.size() != 7:
		check(false, "Chain shaders unavailable")
		return
	for i in 7:
		if not shaders[i].is_valid() or not pipelines[i].is_valid():
			check(false, "Chain pipeline unavailable")
			return
	var ps := bytes(320)
	ps.encode_u32(80 + 68, 1)
	var old := bytes(32)
	for pair in [[0, 20], [8, 7], [16, 22], [24, 23]]:
		old.encode_u32(pair[0], pair[1])
	var candidate_sentinel := bytes(32)
	for i in 4: candidate_sentinel.encode_u32(i * 8, 99)
	var desc := bytes(64)
	for pair in [[0, 2], [4, 9], [12, 0xfffffffe], [20, 7],
			[32, 5], [36, 9], [48, 1], [52, 123], [60, 2]]:
		desc.encode_u32(pair[0], pair[1])
	var particle_receipt := bytes(36)
	for pair in [[0, 1], [4, 9], [16, 1], [20, 2], [24, 2], [28, 123]]:
		particle_receipt.encode_u32(pair[0], pair[1])
	var selector := bytes(4)
	selector.encode_u32(0, 2)
	# particles, eligible, prefix, groups, plan, preparation, active ids,
	# candidate ids, candidate state, ticket, descriptors, receipt, selector, report.
	var initial: Array[PackedByteArray] = [ps, bytes(12), bytes(12), bytes(4),
		bytes(24), bytes(32), old, candidate_sentinel, bytes(36), bytes(28),
		desc, particle_receipt, selector, bytes(4)]
	var chain_buffers: Array[RID] = []
	for data in initial:
		var rid := device.storage_buffer_create(data.size(), data)
		buffers.append(rid)
		chain_buffers.append(rid)
		if not rid.is_valid():
			check(false, "Chain buffer creation failed")
			return
	var mappings := [
		[0, 1, 2, 3, 4, 5], [0, 1, 2, 3, 4, 5], [0, 1, 2, 3, 4, 5],
		[0, 1, 2, 3, 4, 5], [0, 1, 2, 3, 4, 5],
		[0, 1, 4, 5, 6, 7, 8, 9], [10, 8, 11, 12, 13]]
	var chain_sets: Array[RID] = []
	for pass_index in 7:
		var bindings: Array[RDUniform] = []
		for binding in mappings[pass_index].size():
			var uniform := RDUniform.new()
			uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
			uniform.binding = binding
			uniform.add_id(chain_buffers[mappings[pass_index][binding]])
			bindings.append(uniform)
		var uniform_set := device.uniform_set_create(bindings, shaders[pass_index], 0)
		sets.append(uniform_set)
		chain_sets.append(uniform_set)
		if not uniform_set.is_valid():
			check(false, "Chain uniform set creation failed")
			return
	for name in ["normal", "overflow"]:
		var prep := bytes(32)
		var ticket := bytes(28)
		var last_lo := 0xfffffffe if name == "normal" else 0xffffffff
		var last_hi := 0 if name == "normal" else 0x7fffffff
		prep.encode_u32(4, 9)
		prep.encode_u32(12, last_lo)
		prep.encode_u32(16, last_hi)
		for pair in [[0, 2], [4, 9], [12, last_lo], [16, last_hi], [20, 123]]:
			ticket.encode_u32(pair[0], pair[1])
		var inputs: Array[PackedByteArray] = [ps, bytes(12), bytes(12), bytes(4),
			bytes(24), prep, old, candidate_sentinel, bytes(36), ticket,
			desc, particle_receipt, selector, bytes(4)]
		for i in inputs.size():
			device.buffer_update(chain_buffers[i], 0, inputs[i].size(), inputs[i])
		var push := bytes(16)
		push.encode_u32(0, 4)
		push.encode_u32(4, 3)
		push.encode_u32(8, 3)
		var list := device.compute_list_begin()
		for pass_index in 7:
			device.compute_list_bind_compute_pipeline(list, pipelines[pass_index])
			device.compute_list_bind_uniform_set(list, chain_sets[pass_index], 0)
			if pass_index < 6: device.compute_list_set_push_constant(list, push, push.size())
			device.compute_list_dispatch(list, 1, 1, 1)
			device.compute_list_add_barrier(list)
		device.compute_list_end()
		device.submit()
		device.sync() # Test readback only; not a host scheduling policy.
		var prep_result := device.buffer_get_data(chain_buffers[5])
		var candidate_state := device.buffer_get_data(chain_buffers[8])
		var candidate_ids := device.buffer_get_data(chain_buffers[7])
		var selected := device.buffer_get_data(chain_buffers[12]).decode_u32(0)
		var report := device.buffer_get_data(chain_buffers[13]).decode_u32(0)
		check(device.buffer_get_data(chain_buffers[0]) == ps and device.buffer_get_data(chain_buffers[6]) == old,
			name + ": chain changed source snapshot")
		if name == "normal":
			check(prep_result.decode_u32(0) == 1 and candidate_state.decode_u32(0) == 1 and
				candidate_state.decode_u32(12) == 0 and candidate_state.decode_u32(16) == 1 and
				candidate_state.decode_u32(20) == 2 and candidate_state.decode_u32(24) == 2 and
				candidate_state.decode_u32(28) == 123 and selected == 5 and report == 1,
				"Prepare-to-candidate-to-publish chain metadata")
			check(candidate_ids.decode_u32(24) == 0xffffffff and candidate_ids.decode_u32(4) == 1 and
				candidate_ids.decode_u32(8) == 7 and candidate_ids.decode_u32(16) == 22,
				"Chain IDs preserve circular order and live slot")
		else:
			check((prep_result.decode_u32(0) & 2) != 0 and (candidate_state.decode_u32(0) & 2) != 0 and
				candidate_ids == candidate_sentinel and selected == 2 and report == 2,
				"Overflow chain must not publish")

func test_particle_stage() -> void:
	# Stage outputs are synthetic in this isolated test, not interpreter dispatch.
	if shaders.size() < 7 or pipelines.size() < 7 or not shaders[6].is_valid() or not pipelines[6].is_valid():
		check(false, "Particle stage requires the publisher pipeline")
		return
	var text := FileAccess.get_file_as_string("res://LgpkTopologyParticleStage.glsl.inc")
	if not text.begins_with("R\"TOPOLOGY(") or not text.strip_edges().ends_with(")TOPOLOGY\""):
		check(false, "Missing particle stage shader")
		return
	text = text.replace("R\"TOPOLOGY(", "").replace(")TOPOLOGY\"", "").strip_edges()
	var stage_shaders: Array[RID] = []
	var stage_pipelines: Array[RID] = []
	for name in ["INIT", "SEAL"]:
		var source := RDShaderSource.new()
		source.source_compute = text.replace("#version 450", "#version 450\n#define LIBRA_STAGE_" + name)
		var spirv := device.shader_compile_spirv_from_source(source)
		if spirv == null or not spirv.compile_error_compute.is_empty():
			check(false, "Particle stage compilation failed: " + name)
			return
		var shader := device.shader_create_from_spirv(spirv)
		var pipeline := device.compute_pipeline_create(shader)
		shaders.append(shader)
		pipelines.append(pipeline)
		stage_shaders.append(shader)
		stage_pipelines.append(pipeline)
		if not shader.is_valid() or not pipeline.is_valid():
			check(false, "Particle stage pipeline failed")
			return
	var source_particles := bytes(320)
	source_particles.encode_u32(80 + 68, 1)
	var old := bytes(32)
	for pair in [[0, 20], [8, 7], [16, 22], [24, 23]]: old.encode_u32(pair[0], pair[1])
	var ids := old.duplicate()
	ids.encode_u32(0, 0)
	ids.encode_u32(4, 1)
	ids.encode_u32(24, 0xffffffff)
	var flags := bytes(12)
	flags.encode_u32(0, 1)
	flags.encode_u32(4, 1)
	var plans := bytes(24)
	plans.encode_u32(0, 0xffffffff)
	plans.encode_u32(12, 1)
	var identity := bytes(36)
	for pair in [[0, 1], [4, 9], [16, 1], [20, 2], [24, 2], [28, 123]]:
		identity.encode_u32(pair[0], pair[1])
	var ticket := bytes(28)
	for pair in [[0, 2], [4, 9], [12, 0xfffffffe], [20, 123]]: ticket.encode_u32(pair[0], pair[1])
	var desc := bytes(64)
	for pair in [[0, 2], [4, 9], [12, 0xfffffffe], [20, 7],
			[32, 5], [36, 9], [48, 1], [52, 123], [60, 2]]: desc.encode_u32(pair[0], pair[1])
	var selector := bytes(4)
	selector.encode_u32(0, 2)
	var initial: Array[PackedByteArray] = [source_particles, old, ids, flags, plans,
		identity, ticket, bytes(320), bytes(36), desc, selector, bytes(4)]
	var local_buffers: Array[RID] = []
	for data in initial:
		var rid := device.storage_buffer_create(data.size(), data)
		buffers.append(rid)
		local_buffers.append(rid)
		if not rid.is_valid():
			check(false, "Particle stage buffer failed")
			return
	var local_sets: Array[RID] = []
	for shader in [stage_shaders[0], stage_shaders[1], shaders[6]]:
		var map := [0, 1, 2, 3, 4, 5, 6, 7, 8] if shader != shaders[6] else [9, 5, 8, 10, 11]
		var bindings: Array[RDUniform] = []
		for binding in map.size():
			var uniform := RDUniform.new()
			uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
			uniform.binding = binding
			uniform.add_id(local_buffers[map[binding]])
			bindings.append(uniform)
		var uniform_set := device.uniform_set_create(bindings, shader, 0)
		sets.append(uniform_set)
		local_sets.append(uniform_set)
		if not uniform_set.is_valid():
			check(false, "Particle stage uniform set failed")
			return
	for name in ["normal", "missing spawn", "partial spawn", "bad candidate", "bad nonce", "occupied changed", "nonfinite"]:
		var current_ids := ids.duplicate()
		var current_ticket := ticket.duplicate()
		if name == "bad candidate": current_ids.encode_u32(0, 1)
		if name == "bad nonce": current_ticket.encode_u32(20, 124)
		var inputs: Array[PackedByteArray] = [source_particles, old, current_ids, flags, plans,
			identity, current_ticket, bytes(320), bytes(36), desc, selector, bytes(4)]
		for i in inputs.size(): device.buffer_update(local_buffers[i], 0, inputs[i].size(), inputs[i])
		var push := bytes(16)
		push.encode_u32(0, 4)
		push.encode_u32(4, 3)
		push.encode_u32(8, 3)
		var list := device.compute_list_begin()
		device.compute_list_bind_compute_pipeline(list, stage_pipelines[0])
		device.compute_list_bind_uniform_set(list, local_sets[0], 0)
		device.compute_list_set_push_constant(list, push, push.size())
		device.compute_list_dispatch(list, 1, 1, 1)
		device.compute_list_end()
		device.submit()
		device.sync() # Test-only upload/readback boundary.
		var simulated := source_particles.duplicate()
		if name != "missing spawn":
			simulated.encode_float(3 * 80 + 28, 1.0)
			simulated.encode_u32(3 * 80 + 68, 1)
		if name != "missing spawn" and name != "partial spawn":
			simulated.encode_float(28, 1.0)
			simulated.encode_u32(68, 1)
		if name == "occupied changed": simulated.encode_u32(80 + 64, 77)
		if name == "nonfinite": simulated.encode_u32(0, 0x7f800000)
		device.buffer_update(local_buffers[7], 0, simulated.size(), simulated)
		list = device.compute_list_begin()
		device.compute_list_bind_compute_pipeline(list, stage_pipelines[1])
		device.compute_list_bind_uniform_set(list, local_sets[1], 0)
		device.compute_list_set_push_constant(list, push, push.size())
		device.compute_list_dispatch(list, 1, 1, 1)
		device.compute_list_add_barrier(list)
		device.compute_list_bind_compute_pipeline(list, pipelines[6])
		device.compute_list_bind_uniform_set(list, local_sets[2], 0)
		device.compute_list_dispatch(list, 1, 1, 1)
		device.compute_list_end()
		device.submit()
		device.sync()
		var result := device.buffer_get_data(local_buffers[8])
		var selected := device.buffer_get_data(local_buffers[10]).decode_u32(0)
		var report := device.buffer_get_data(local_buffers[11]).decode_u32(0)
		check(device.buffer_get_data(local_buffers[0]) == source_particles, name + ": source changed")
		if name == "normal":
			check(result.decode_u32(0) == 1 and result.decode_u32(24) == 2 and
				result.decode_u32(28) == 123 and selected == 5 and report == 1, name + ": receipt")
		else:
			check((result.decode_u32(0) & 2) != 0 and selected == 2 and report == 2,
				name + ": must fail closed")

func finish() -> void:
	for rid in sets:
		if rid.is_valid(): device.free_rid(rid)
	for rid in pipelines:
		if rid.is_valid(): device.free_rid(rid)
	for rid in shaders:
		if rid.is_valid(): device.free_rid(rid)
	for rid in buffers:
		if rid.is_valid(): device.free_rid(rid)
	device.free()
	print("GPU topology prepare readback failures: ", failures)
	quit(0 if failures == 0 else 1)
