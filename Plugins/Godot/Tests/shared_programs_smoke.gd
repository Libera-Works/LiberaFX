extends SceneTree

# #311: the compute programs of the fluids, Post Process, Scene Depth, the render target layers and the compute topologies
# are shared (LiberaFxGodotShaderCache.h), so no user may free one another user still holds. Per kind, with a scene (its
# own viewport, camera and effect) as the user:
#   - A and B run together: B makes no program;
#   - A ends, camera and all: B goes on with a right result;
#   - B ends too, then C is made new: a right result again. It makes no program either, except the topology kernels: their
#     device ends with its last ribbon, so C makes them again on a new one.
# A result is right when it could not come from an earlier frame: each check clears or advances first.
# Forward+ runs every kind; Mobile has no Post Process composite and leaves that one out.
const GpuParticles := preload("res://gpu_particles.generated.gd")
const SLOT := "Distortion"
const SIZE := Vector2i(128, 128)
var failures := 0
var slot_texture := RID()
var probe: Variant


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func programs() -> int:
	return int(probe.call("_test_shader_cache").programs)


func frames(count: int) -> void:
	for frame in count:
		await process_frame
	await RenderingServer.frame_post_draw


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	probe = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(probe)
	var kinds := ["fluid_2d", "fluid_3d", "scene_depth", "layer", "topology"]
	if RenderingServer.get_current_rendering_method() == "forward_plus":
		kinds.push_front("post_process") # first: every camera an effect is seen by gets this program
	for kind: String in kinds:
		await share(kind)
	probe.free()
	if slot_texture.is_valid():
		ClassDB.class_call_static("LiberaRenderTargets", "unregister_render_target", SLOT)
		RenderingServer.get_rendering_device().free_rid(slot_texture)
	if failures == 0:
		print("PASS: Godot shared programs: one user ends, the other goes on, a new one starts (%s)" % ", ".join(kinds))
	quit(1 if failures else 0)


func share(kind: String) -> void:
	var before := programs()
	var a: Dictionary = await begin(kind)
	check(await right(a), kind + ": A alone")
	var first := programs()
	check(first > before, kind + ": A makes its programs (%d)" % (first - before))
	var b: Dictionary = await begin(kind)
	check(await right(b), kind + ": B beside A")
	check(await right(a), kind + ": A beside B")
	check(programs() == first, kind + ": B makes no program (%d)" % (programs() - first))
	await end(a)
	check(await right(b), kind + ": B after A has ended")
	await end(b)
	var c: Dictionary = await begin(kind)
	check(await right(c), kind + ": C after both have ended")
	var again := programs() - first
	check(again == (5 if kind == "topology" else 0), kind + ": C makes %d programs" % again)
	await end(c)
	print("shared_programs_smoke: %s: %d programs by A, %d by C" % [kind, first - before, again])


func begin(kind: String) -> Dictionary:
	var viewport := SubViewport.new()
	viewport.size = SIZE
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.3, 0.3, 0.3)
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	viewport.world_3d.environment = environment
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.make_current()
	var user := {"kind": kind, "viewport": viewport, "players": []}
	match kind:
		"fluid_2d":
			add(user, "fluid-only").set_process_internal(false)
		"fluid_3d":
			add(user, "Fluid3DSmoke").set_process_internal(false)
		"scene_depth":
			# A quad at z = 0 seen from z = -5: the particles fall onto the depth this camera draws.
			camera.position = Vector3(0, 0, -5)
			camera.rotation = Vector3(0, PI, 0)
			var quad := MeshInstance3D.new()
			quad.mesh = QuadMesh.new()
			quad.mesh.size = Vector2(40, 40)
			var material := StandardMaterial3D.new()
			material.cull_mode = BaseMaterial3D.CULL_DISABLED
			quad.material_override = material
			viewport.add_child(quad)
			add(user, "gpu-scene-depth")
			await frames(90)
		"layer":
			camera.projection = Camera3D.PROJECTION_ORTHOGONAL
			camera.size = 16.0
			camera.position = Vector3(0, 0, 20)
			camera.far = 100.0
			register_slot()
			var player: Variant = add(user, "slot-direct-model")
			player.set_process_internal(false)
			for step in 60:
				check(player._advance(1.0 / 60.0) == 0, "layer: advance")
			await frames(4)
		"topology":
			for backend in [0, 1]: # the CPU as the measure, then the kernels
				add(user, "trail", backend).set_process_internal(false)
		"post_process":
			var holder := Node3D.new()
			holder.position = Vector3(0, 0, -10) # as in post_process_smoke: 10 m in front of the camera
			viewport.add_child(holder)
			add(user, "post-process", -1, holder)
			await frames(48)
	return user


func add(user: Dictionary, name: String, backend := -1, parent: Node = null) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	(parent if parent != null else user.viewport).add_child(player)
	if backend >= 0:
		player.topology_backend = backend
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", ImageTexture.create_from_image(image))
	if name.begins_with("slot-"):
		var cube := BoxMesh.new()
		var green := StandardMaterial3D.new()
		green.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		green.albedo_color = Color(0.0, 0.6, 0.0)
		cube.material = green
		player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube)
	var bytes := FileAccess.get_file_as_bytes("res://%s.lfxp" % name)
	if name == "gpu-scene-depth":
		bytes[28] = 0 # as in scene_depth_smoke: a manually ended root
	check(player._play_package(bytes) == 0, "%s plays: %s" % [name, player.get_gpu_error()])
	user.players.append(player)
	return player


# The slot's texture is the game's own, so its texels can be read back and cleared between two checks.
func register_slot() -> void:
	if slot_texture.is_valid():
		return
	var format := RDTextureFormat.new()
	format.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	format.width = SIZE.x
	format.height = SIZE.y
	format.usage_bits = RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT \
			| RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_TO_BIT
	slot_texture = RenderingServer.get_rendering_device().texture_create(format, RDTextureView.new())
	check(ClassDB.class_call_static("LiberaRenderTargets", "register_render_target", SLOT, slot_texture), "layer: the slot's texture is registered")


func end(user: Dictionary) -> void:
	for player in user.players:
		player.stop()
		player.free()
	user.viewport.queue_free()
	await frames(4)


func right(user: Dictionary) -> bool:
	var player: Variant = user.players[0]
	match user.kind:
		"fluid_2d":
			return await fluid(player, "_test_read_fluid_fields", "dye")
		"fluid_3d":
			return await fluid(player, "_test_read_fluid_3d", "published")
		"scene_depth":
			await frames(30) # a particle without depth falls on
			var gpu: Dictionary = player.call("_test_read_gpu_particles", 0)
			var state: PackedByteArray = gpu.get("state", PackedFloat32Array()).to_byte_array()
			var alive := 0
			var lowest := 1e9
			var highest := -1e9
			for index in int(gpu.get("capacity", 0)):
				if GpuParticles.alive(state, index):
					alive += 1
					var z: float = GpuParticles.position(state, index).z
					lowest = minf(lowest, z)
					highest = maxf(highest, z)
			print("OBS: scene_depth: %d alive, z %.3f .. %.3f" % [alive, lowest, highest])
			return alive == 16 and lowest > 0.0 and highest < 1.0
		"layer":
			var rd := RenderingServer.get_rendering_device()
			rd.texture_clear(slot_texture, Color(0, 0, 0, 0), 0, 1, 0, 1)
			# Only this user's viewport draws into the slot now.
			var others: Array = root.get_children().filter(func(node): return node is SubViewport and node != user.viewport)
			for other in others:
				other.render_target_update_mode = SubViewport.UPDATE_DISABLED
			await frames(3)
			rd.texture_clear(slot_texture, Color(0, 0, 0, 0), 0, 1, 0, 1)
			await frames(3)
			for other in others:
				other.render_target_update_mode = SubViewport.UPDATE_ALWAYS
			var bytes := rd.texture_get_data(slot_texture, 0)
			var texels := 0
			for i in SIZE.x * SIZE.y:
				if absf(bytes.decode_half(i * 8)) + absf(bytes.decode_half(i * 8 + 2)) > 0.001:
					texels += 1
			print("OBS: layer: %d texels" % texels)
			return texels > 5
		"topology":
			var kernels: Variant = user.players[1]
			var updates := int(kernels.get_topology_ribbons().compute_updates)
			for step in 30:
				if player._advance(1.0 / 60.0) != 0 or kernels._advance(1.0 / 60.0) != 0:
					return false
			var cpu: Dictionary = player.get_topology_ribbons()
			var gpu: Dictionary = kernels.get_topology_ribbons()
			var same: bool = cpu.vertices.size() == gpu.vertices.size() and cpu.vertices.size() > 0
			for k in (cpu.vertices.size() if same else 0):
				same = same and absf(cpu.vertices[k] - gpu.vertices[k]) <= 1e-3 * maxf(1.0, absf(cpu.vertices[k]))
			print("OBS: topology: %d floats, %d updates, fallback %s" % [gpu.vertices.size(), int(gpu.compute_updates) - updates, gpu.fallback_name])
			return same and int(gpu.compute_updates) > updates and gpu.fallback == 0
		"post_process":
			await frames(3)
			var image: Image = user.viewport.get_texture().get_image()
			var centre := image.get_pixel(SIZE.x / 2, SIZE.y / 2)
			print("OBS: post_process: centre ", centre)
			return centre.r - centre.g > 0.05 and centre.r > 0.36 # a red flash over the grey 0.3
	return false


func fluid(player: Variant, hook: String, field: String) -> bool:
	var sums := []
	for part in 2:
		for step in 8:
			if player._advance(1.0 / 30.0) != 0:
				return false
		await frames(1)
		var fields: Dictionary = player.call(hook)
		if int(fields.get("result", -1)) != 0:
			print("OBS: ", hook, ": ", fields.get("error", ""))
			return false
		var sum := 0.0
		for value: float in fields[field]:
			sum += absf(value)
		sums.append(sum)
	print("OBS: ", field, " ", sums)
	return sums[0] > 0.0 and is_finite(sums[1]) and sums[1] != sums[0]
