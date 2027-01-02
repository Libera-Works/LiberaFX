extends SceneTree

# #103 Engine Mesh preview over the engine connection, as Unreal's Libera.Editor.EngineMeshPreview: asset_mesh returns
# a res:// mesh's positions, normals and triangles with Godot's basis (axes 1,2,-3, metres). Copy
# liberafx_resource_adapter.gd next to this script. Headless is fine.

const Adapter = preload("res://liberafx_resource_adapter.gd")


func _initialize() -> void:
	var box := BoxMesh.new()
	box.size = Vector3(2, 2, 2)
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, box.get_mesh_arrays())
	if not check(ResourceSaver.save(mesh, "res://engine_mesh_preview_box.tres") == OK, "Save the mesh"):
		return
	var text := Adapter.process_request(JSON.stringify(
			{"type": "asset_mesh", "requestId": "7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182", "path": "res://engine_mesh_preview_box.tres"}))
	print("OBS: axes text ", text.substr(text.find("\"axes\""), 40))
	var reply: Dictionary = JSON.parse_string(text)
	DirAccess.remove_absolute(ProjectSettings.globalize_path("res://engine_mesh_preview_box.tres"))
	if not check(reply.get("error") == null and reply.get("operation") == "mesh", "Reply: " + str(reply.get("error"))):
		return
	var positions := Marshalls.base64_to_raw(reply["positions"]).to_float32_array()
	var normals := Marshalls.base64_to_raw(reply["normals"]).to_float32_array()
	var indices := Marshalls.base64_to_raw(reply["indices"]).to_int32_array()
	var extent := 0.0
	for value in positions:
		extent = maxf(extent, absf(value))
	print("OBS: points ", positions.size() / 3, ", triangles ", indices.size() / 3, ", extent ", extent, ", axes ", reply["axes"])
	if not check(indices.size() / 3 == 12 and int(reply["sourceTriangles"]) == 12, "The box has 12 triangles"):
		return
	if not check(normals.size() == positions.size() and is_equal_approx(extent, 1.0), "Positions and normals in metres"):
		return
	if not check(Array(reply["axes"]).map(func(a): return int(a)) == [1, 2, -3] and int(reply["unitsPerMetre"]) == 1, "Godot basis"):
		return
	var missing: Dictionary = JSON.parse_string(Adapter.process_request(JSON.stringify(
			{"type": "asset_mesh", "requestId": "7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182", "path": "res://no_such_mesh.tres"})))
	if not check(missing.get("error") is String, "A missing mesh is an error"):
		return
	# #481: a texture has a picture at once. Only Godot's editor draws one of a mesh, so without it the answer is an error, and no grey square.
	var picture := Image.create(4, 2, false, Image.FORMAT_RGB8)
	picture.fill(Color.RED)
	ResourceSaver.save(ImageTexture.create_from_image(picture), "res://engine_mesh_preview_red.tres")
	ResourceSaver.save(mesh, "res://engine_mesh_preview_box.tres")
	var red := thumbnail("res://engine_mesh_preview_red.tres")
	var none := thumbnail("res://engine_mesh_preview_box.tres")
	for made in ["res://engine_mesh_preview_red.tres", "res://engine_mesh_preview_box.tres"]:
		DirAccess.remove_absolute(ProjectSettings.globalize_path(made))
	var shown := Image.new()
	if not check(red.get("error") == null and shown.load_png_from_buffer(Marshalls.base64_to_raw(red["imageBase64"])) == OK, "A texture has a picture: " + str(red.get("error"))):
		return
	if not check(shown.get_size() == Vector2i(64, 64) and shown.get_pixel(32, 32).is_equal_approx(Color.RED), "The picture is the texture"):
		return
	if not check(none.get("error") is String and not none.has("imageBase64"), "A mesh has no picture outside of Godot's editor"):
		return
	print("PASS: Godot Engine Mesh preview matches Unreal")
	quit(0)


func thumbnail(path: String) -> Dictionary:
	return JSON.parse_string(Adapter.process_request(JSON.stringify(
			{"type": "asset_thumbnail", "requestId": "7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182", "path": path, "size": 64})))


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
