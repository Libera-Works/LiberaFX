extends SceneTree

# #300 (docs/design/shared-materials.md): the material copies LIBERA FX makes belong to the template, not to the effect.
# Four effects of one package hold as many copies as one effect, GPU models of every effect draw the same Mesh, and the
# last effect frees them. cpu-metaball has no material, so it draws with the plain Procedural Material, which each effect sets its
# own values on (no copy). gpu-model keeps its model's own material (no copy at all); plain-gpu-model has an Engine Material,
# so its prepared Mesh is the copy they share.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	# A material with a texture-free slot of its own, so the prepared Mesh is a copy of the bound one.
	var cube := BoxMesh.new()
	cube.material = StandardMaterial3D.new()
	for package in ["res://cpu-metaball.lfxp", "res://gpu-model.lfxp", "res://plain-gpu-model.lfxp"]:
		if not await shared(package, cube):
			return
	print("SHARED_MATERIAL_SMOKE_PASS")
	quit(0)


func shared(package: String, cube: Mesh) -> bool:
	var bytes := FileAccess.get_file_as_bytes(package)
	if not check(not bytes.is_empty(), package + " exists"):
		return false
	var players: Array = []
	var one := 0
	var engine_material := StandardMaterial3D.new()
	for index in 4:
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		root.add_child(player)
		players.append(player)
		if not check(player.set_mesh_binding("/Engine/BasicShapes/Cube.Cube", cube) == 0, "Cube binds"):
			return false
		player.set_material_binding("/Game/LiberaTests/M_Parameters", engine_material)
		if not check(player._play_package(bytes) == 0, package + " plays: " + player.get_gpu_error()):
			return false
		for frame in 10:
			await process_frame
		if index == 0:
			one = held(player)
	var four := held(players[0])
	print("OBS: %s holds %d copies for one effect, %d for four" % [package, one, four])
	if not check(four == one, "%s: four effects hold the copies of one (%d, %d)" % [package, one, four]):
		return false
	if package.contains("metaball") and not check(one == 0, "A CPU Metaball without a material draws with a Procedural Material of its effect, no copy (%d)" % one):
		return false
	if package.contains("plain") and not check(one == 1, "A GPU model with an Engine Material draws one prepared copy (%d)" % one):
		return false
	var meshes := {}
	for player in players:
		find_meshes(player, meshes)
	if not check(package.contains("metaball") or meshes.size() == 1, "GPU models draw one Mesh (%d)" % meshes.size()):
		return false
	var last: Variant = players.pop_back()
	last.stop()
	for player in players:
		player.queue_free()
	for frame in 5:
		await process_frame
	if not check(held(last) == 0, "%s: the last effect frees the copies (%d left)" % [package, held(last)]):
		return false
	last.queue_free()
	await process_frame
	return true


func held(player: Variant) -> int:
	return player.get_render_stats().get("shared_materials", -1)


func find_meshes(node: Node, out: Dictionary) -> void:
	for child in node.get_children():
		if child is MultiMeshInstance3D and child.multimesh and child.multimesh.mesh is BoxMesh:
			out[child.multimesh.mesh.get_instance_id()] = true
		find_meshes(child, out)


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("SHARED_MATERIAL_SMOKE_FAIL: " + message)
		quit(1)
	return condition
