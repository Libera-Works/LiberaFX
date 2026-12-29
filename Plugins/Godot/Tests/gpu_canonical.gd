extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Test-only direct dispatch of the exact shader embedded by PackageGpuRenderer.
# Inputs, packets and expected values come from the current Core test exporter.
var device: RenderingDevice
var shader: RID
var pipeline: RID
var failures := 0
var comparisons := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	print("Godot %s; adapter: %s; driver: %s" % [
		Engine.get_version_info().string, RenderingServer.get_video_adapter_name(),
		RenderingServer.get_video_adapter_api_version()])
	device = RenderingServer.create_local_rendering_device()
	if device == null:
		fail("A Vulkan local RenderingDevice is required")
		quit(1)
		return
	# The shader SDK's generated Godot source (gpu-particle): the header only declares it, the .cpp holds the
	# GLSL in one raw string, split into adjacent raw string chunks (MSVC limits one literal's length). Only the
	# first constant is read: the file also holds other kernels (ClearEvents), each with its own #version.
	var header_text := FileAccess.get_file_as_string("res://LiberaGpuParticle.cpp")
	var source_text := ""
	var begin := header_text.find("R\"LFX(")
	while begin >= 0:
		var end := header_text.find(")LFX\"", begin + 6)
		if end < 0:
			break
		source_text += header_text.substr(begin + 6, end - begin - 6)
		# The first constant (the Simulate kernel) ends at its ';'; later constants are other kernels.
		if header_text.substr(end + 5).strip_edges().begins_with(";"):
			break
		begin = header_text.find("R\"LFX(", end + 5)
	if source_text.is_empty():
		fail("Unexpected generated shader header format")
		quit(1)
		return
	var source := RDShaderSource.new()
	source.source_compute = source_text
	var spirv := device.shader_compile_spirv_from_source(source)
	if spirv == null or not spirv.compile_error_compute.is_empty():
		fail("Compute shader compilation failed: " + (spirv.compile_error_compute if spirv != null else "no SPIR-V"))
		quit(1)
		return
	shader = device.shader_create_from_spirv(spirv)
	pipeline = device.compute_pipeline_create(shader)
	if not shader.is_valid() or not pipeline.is_valid():
		fail("Could not create compute shader/pipeline")
		quit(1)
		return
	var math: Variant = JSON.parse_string(FileAccess.get_file_as_string("res://math.reference.json"))
	var noise: Variant = JSON.parse_string(FileAccess.get_file_as_string("res://noise.reference.json"))
	if not (math is Dictionary and noise is Dictionary):
		fail("Missing or invalid Core reference files")
	else:
		run_math(math)
		run_noise(noise)
	device.free_rid(pipeline)
	device.free_rid(shader)
	device.free()
	print("Godot Vulkan canonical result: %d scalar comparisons, %d failures" % [comparisons, failures])
	quit(0 if failures == 0 else 1)


func run_math(reference: Dictionary) -> void:
	var cases: Array = reference.cases
	var groups := {}
	for item in cases:
		var id: String = item.kernelId
		if not groups.has(id):
			groups[id] = []
		groups[id].append(item)
	if cases.size() != 4236 or groups.size() != 55:
		fail("Unexpected canonical math coverage: %d cases / %d kernels" % [cases.size(), groups.size()])
		return
	for id in groups:
		var items: Array = groups[id]
		var output := dispatch("math." + id + ".lgpk", items)
		if output.is_empty():
			continue
		for i in items.size():
			var item: Dictionary = items[i]
			var offset: int = GpuParticles.OFFSETS.get(item.outputAttribute, -1)
			if offset < 0:
				fail("Unknown math output attribute: " + str(item.outputAttribute))
				continue
			check_values("%s[%d]" % [id, i], output, i * GpuParticles.STRIDE + offset, item.expected,
				item.absoluteTolerance, item.relativeTolerance)
			check_alive(id, output, i)
	print("Math: %d cases / %d kernels" % [cases.size(), groups.size()])


func run_noise(reference: Dictionary) -> void:
	var cases: Array = reference.cases
	if cases.size() != 16:
		fail("Unexpected canonical noise coverage: %d" % cases.size())
		return
	var output := dispatch("noise.noise.lgpk", cases)
	if output.is_empty():
		return
	var curls := {}
	for i in cases.size():
		var item: Dictionary = cases[i]
		var label: String = item.label
		for spec in [["expectedPosition", "Position"], ["expectedVelocity", "Velocity"], ["expectedColor", "Color"], ["expectedSize", "Size"]]:
			check_values(label + "." + spec[0], output, i * GpuParticles.STRIDE + GpuParticles.OFFSETS[spec[1]], item[spec[0]],
				reference.floatTolerance, 0.0)
		check_alive(label, output, i)
		curls[label] = GpuParticles.position(output, i)
	var divergence: float = ((curls.divergence_plus_x.x - curls.divergence_minus_x.x) +
		(curls.divergence_plus_y.y - curls.divergence_minus_y.y) +
		(curls.divergence_plus_z.z - curls.divergence_minus_z.z)) / (2.0 * reference.finiteDifferenceEpsilon)
	if not is_finite(divergence) or absf(divergence) > reference.divergenceTolerance:
		fail("Curl divergence outside tolerance: %s" % divergence)
	var seed_delta: Vector3 = (curls.positive - curls.seed_one).abs()
	if maxf(maxf(seed_delta.x, seed_delta.y), seed_delta.z) <= reference.floatTolerance:
		fail("Noise seed variation is not observable")
	var guard := dispatch("noiseguards.noiseGuards.lgpk", [cases[0]])
	if not guard.is_empty():
		check_values("noise guards position", guard, 0, [0.0, 0.0, 0.0], reference.floatTolerance, 0.0)
		check_values("noise guards velocity", guard, GpuParticles.OFFSETS.Velocity, [0.0, 0.0, 0.0], reference.floatTolerance, 0.0)
		check_alive("noise guards", guard, 0)
	print("Noise: %d cases, guards, seed variation, curl divergence %s" % [cases.size(), str(divergence)])


func dispatch(packet_name: String, cases: Array) -> PackedByteArray:
	var packet := FileAccess.get_file_as_bytes("res://" + packet_name)
	if packet.size() < 64 or packet.decode_u32(20) != 1:
		fail("Missing or non-update packet: " + packet_name)
		return PackedByteArray()
	if packet.decode_u32(52) & 0xffff != GpuParticles.LAYOUT:
		fail("The particles of the packet do not have every row: " + packet_name)
		return PackedByteArray()
	var data := PackedByteArray()
	data.resize(cases.size() * GpuParticles.STRIDE)
	data.fill(0)
	for i in cases.size():
		var item: Dictionary = cases[i]
		var at := i * GpuParticles.STRIDE
		for j in 3:
			data.encode_float(at + GpuParticles.OFFSETS.Position + 4 * j, item.get("inputPosition", [0, 0, 0])[j])
			data.encode_float(at + GpuParticles.OFFSETS.Velocity + 4 * j, item.get("inputVelocity", [0, 0, 0])[j])
		data.encode_float(at + GpuParticles.OFFSETS.Lifetime, 1000.0)
		for j in 4:
			data.encode_float(at + GpuParticles.OFFSETS.Color + 4 * j, item.get("inputColor", [1, 1, 1, 1])[j])
		data.encode_float(at + GpuParticles.OFFSETS.Size, 1.0)
		data.encode_float(at + GpuParticles.OFFSETS.Size + 4, 1.0)
		data.encode_u32(at + GpuParticles.OFFSETS.Seed, int(item.get("seed", 0)))
	var zero := PackedByteArray()
	zero.resize(560)
	zero.fill(0)
	# FieldMappings: 4 x 4 texture-slot rows, then the #128 Owner Discontinuity rows 16-21 (none: identity Delta Matrix)
	# and the #182 Emitter Delta rows 22-26 (none: identity Delta Matrix, zero Delta Position), then the #437 birth rows
	# 27-34 (zero: births are not spread).
	var mappings := zero.duplicate()
	for row in 4:
		mappings.encode_float((18 + row) * 16 + row * 4, 1.0)
		mappings.encode_float((22 + row) * 16 + row * 4, 1.0)
	var registers := maxi(1, packet.decode_u32(16)) * cases.size() * 4  # #225: register words
	# gpu-particle bindings: 0 Particles, 1 CustomData, 2 Registers, 3 Instructions, 4 WorldFieldData,
	# 5 Events (#175), 6 FieldMappings, 7 Instances (#274), 8..11 FlowMap0..3 (sampler + texture),
	# 12 SpawnState (#212).
	var buffers: Array[RID] = [
		device.storage_buffer_create(data.size(), data),
		device.storage_buffer_create(16, zero.slice(0, 16)),
		device.storage_buffer_create(registers),
		device.storage_buffer_create(packet.size(), packet),
		device.storage_buffer_create(32, zero.slice(0, 32)),
		device.storage_buffer_create(GpuParticles.STRIDE, zero.slice(0, GpuParticles.STRIDE)),
		device.storage_buffer_create(mappings.size(), mappings),
		device.storage_buffer_create(mappings.size(), mappings)] # Instances: not read by one system
	var format := RDTextureFormat.new()
	format.format = RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT
	format.width = 1
	format.height = 1
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT
	var texture := device.texture_create(format, RDTextureView.new(), [zero.slice(0, 16)])
	var sampler := device.sampler_create(RDSamplerState.new())
	var uniforms: Array[RDUniform] = []
	for binding in buffers.size():
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		uniform.binding = binding
		uniform.add_id(buffers[binding])
		uniforms.append(uniform)
	for slot in 4:
		var uniform := RDUniform.new()
		uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
		uniform.binding = buffers.size() + slot
		uniform.add_id(sampler)
		uniform.add_id(texture)
		uniforms.append(uniform)
	var spawn_state := device.storage_buffer_create(64, zero.slice(0, 64))
	var spawn_uniform := RDUniform.new()
	spawn_uniform.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
	spawn_uniform.binding = buffers.size() + 4
	spawn_uniform.add_id(spawn_state)
	uniforms.append(spawn_uniform)
	buffers.append(spawn_state)
	buffers.append(texture)
	buffers.append(sampler)
	var uniform_set := device.uniform_set_create(uniforms, shader, 0)
	if not uniform_set.is_valid():
		fail("Uniform set creation failed: " + packet_name)
		for buffer in buffers:
			device.free_rid(buffer)
		return PackedByteArray()
	# 128-byte push constants; Capacity only (no spawn, zero time and emitter rows).
	var push := PackedByteArray()
	push.resize(128)
	push.fill(0)
	push.encode_u32(0, cases.size())
	var list := device.compute_list_begin()
	device.compute_list_bind_compute_pipeline(list, pipeline)
	device.compute_list_bind_uniform_set(list, uniform_set, 0)
	device.compute_list_set_push_constant(list, push, push.size())
	device.compute_list_dispatch(list, (cases.size() + 63) / 64, 1, 1)
	device.compute_list_end()
	device.submit()
	device.sync()
	var output := device.buffer_get_data(buffers[0])
	device.free_rid(uniform_set)
	for buffer in buffers:
		device.free_rid(buffer)
	if output.size() != data.size():
		fail("Readback size mismatch: " + packet_name)
		return PackedByteArray()
	return output


func check_values(label: String, output: PackedByteArray, offset: int, expected: Array,
		absolute: float, relative: float) -> void:
	for lane in expected.size():
		var actual := output.decode_float(offset + lane * 4)
		# JSON gives a double; the particle holds a float, and some cases allow no difference.
		var target: float = PackedFloat32Array([expected[lane]])[0]
		comparisons += 1
		if not is_finite(actual) or absf(actual - target) > absolute + relative * absf(target):
			fail("%s[%d]: GPU %s expected %s (abs %s rel %s)" %
				[label, lane, str(actual), str(target), str(absolute), str(relative)])


func check_alive(label: String, output: PackedByteArray, index: int) -> void:
	if not GpuParticles.alive(output, index):
		fail(label + ": particle is not alive")


func fail(message: String) -> void:
	failures += 1
	push_error(message)
