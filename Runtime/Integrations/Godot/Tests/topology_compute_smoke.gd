extends SceneTree

# Topology backend (#88, docs/design/topology-backend.md): each CPU particle topology fixture plays twice, with
# topology_backend Parent (the CPU) and ComputeOnly (the gpu-topology kernels on a local RenderingDevice), and the
# Ribbon renderers' vertices must match every frame. Same as Unreal's Libera.Runtime.TopologyCompute. The fixtures' fountain
# needs Forward+ or Mobile (procedural textures); the NoCompute fallback (Compatibility) is covered by
# liberafx_interop_topology_backend_tests and handled below when a device has no compute.
# Fixtures: dotnet run --project Tests -- --topology-fixtures <dir>.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var compute := RenderingServer.get_rendering_device() != null
	print("OBS: rendering method ", RenderingServer.get_current_rendering_method(), " compute=", compute)
	var image := Image.create_empty(2, 2, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	var white := ImageTexture.create_from_image(image)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var names := ["trail", "chain", "spatial", "shortest-path", "propagation", "sequential", "merged", "chain-placed"]
	var pairs: Array = []
	for name: String in names:
		var bytes := FileAccess.get_file_as_bytes("res://" + name + ".lfxp")
		if not check(not bytes.is_empty(), "Fixture " + name + " exists"):
			return
		var pair: Array = []
		for backend in [0, 1]:
			var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
			root.add_child(player)
			player.topology_backend = backend
			player.set_texture_binding("/Game/T_Ribbon", white)
			player.set_texture_binding("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", white)
			if not check(player.play_package(bytes) == 0, "Play " + name + ": " + player.get_gpu_error()):
				return
			player.set_process(false)
			pair.append(player)
		pairs.append(pair)
	var most: Array = []
	most.resize(names.size())
	most.fill(0)
	for step in 60:
		for pair in pairs:
			for player in pair:
				if not check(player.advance(1.0 / 60.0) == 0, "Advance"):
					return
		for i in names.size():
			var cpu: Dictionary = pairs[i][0].get_topology_ribbons()
			var gpu: Dictionary = pairs[i][1].get_topology_ribbons()
			if not check(cpu.compute_updates == 0 and cpu.backend == 0, names[i] + ": Parent stays on the CPU"):
				return
			if not check(gpu.backend == 1, names[i] + ": the host is ComputeOnly"):
				return
			if compute:
				if not check(gpu.cpu_updates == 0 and gpu.fallback == 0,
						"%s step %d: ComputeOnly ran on the CPU (%s)" % [names[i], step, gpu.fallback_name]):
					return
			elif not check(gpu.compute_updates == 0 and gpu.fallback_name == "NoCompute",
					"%s: without compute the fallback is NoCompute (%s)" % [names[i], gpu.fallback_name]):
				return
			var a: PackedFloat32Array = cpu.vertices
			var b: PackedFloat32Array = gpu.vertices
			if not check(a.size() == b.size(), "%s step %d: %d CPU floats, %d compute" % [names[i], step, a.size(), b.size()]):
				return
			for k in a.size():
				if absf(a[k] - b[k]) > 1e-3 * maxf(1.0, absf(a[k])):
					check(false, "%s step %d float %d: CPU %f compute %f" % [names[i], step, k, a[k], b[k]])
					return
			most[i] = maxi(most[i], a.size())
	for i in names.size():
		var gpu: Dictionary = pairs[i][1].get_topology_ribbons()
		print("OBS: ", names[i], " vertex_floats=", most[i], " compute_updates=", gpu.compute_updates,
				" cpu_updates=", gpu.cpu_updates, " fallback=", gpu.fallback_name)
		if not check(most[i] > 0, names[i] + " draws a ribbon"):
			return
		if compute and not check(gpu.compute_updates > 0, names[i] + " ran on compute"):
			return
	for pair in pairs:
		for player in pair:
			player.stop()
			player.free()
	print("PASS: ComputeOnly topologies draw what Parent draws (compute=", compute, ")")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
