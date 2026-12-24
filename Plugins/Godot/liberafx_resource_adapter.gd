extends RefCounted
## Handles Content Window asset browsing and Resource Identity queries over res://.

const PROJECT_ID_SETTING := "liberafx/resource_identity/project_id"
const MAX_SCAN_ASSETS := 1024


static func process_request(request_json: String) -> String:
	var parsed: Variant = JSON.parse_string(request_json)
	if not parsed is Dictionary:
		return JSON.stringify({"type": "asset_result", "operation": "invalid", "error": "Invalid JSON request."})
	var req: Dictionary = parsed
	var req_type := str(req.get("type", ""))
	var req_id := str(req.get("requestId", ""))
	if req_id.is_empty():
		return JSON.stringify({"type": "asset_result", "operation": "invalid", "error": "Missing requestId."})
	match req_type:
		"asset_catalog":
			return _handle_folders(req, req_id) if bool(req.get("foldersOnly", false)) else _handle_catalog(req, req_id)
		"asset_details":
			return _handle_details(req, req_id)
		"asset_thumbnail":
			return _handle_thumbnail(req, req_id)
		"asset_mesh":
			return _handle_mesh(req, req_id)
		"asset_import":
			return _handle_import(req, req_id)
		"resource_identity_project":
			return _handle_project(req, req_id)
		"resource_identity_probe":
			return _handle_probe(req, req_id)
		"resource_identity_schema":
			return _handle_schema(req, req_id)
		"resource_identity_parameter_probe":
			return _handle_parameter_probe(req, req_id)
		_:
			return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "invalid", "error": "Unsupported request type."})


# #450: a picture that LIBERA FX has written into this project becomes a texture now, also while the editor window is in
# the background. A reimport keeps the settings that the user changed in the Import dock.
static func _handle_import(req: Dictionary, req_id: String) -> String:
	var reply := {"type": "asset_result", "requestId": req_id, "operation": "import"}
	var file := str(req.get("file", "")).simplify_path()
	var path := ProjectSettings.localize_path(file)
	if not Engine.is_editor_hint():
		reply["error"] = "Only the Godot editor imports files."
	elif not path.begins_with("res://") or path.get_extension().to_lower() != "png":
		reply["error"] = "The file is not a PNG of this project: " + file
	elif not FileAccess.file_exists(path):
		reply["error"] = "The file does not exist: " + file
	else:
		# Asked by name, because an exported game has no such object and would not load this script.
		var files: Object = Engine.get_singleton("EditorInterface").call("get_resource_filesystem")
		if files.call("get_filesystem_path", path.get_base_dir()) == null or bool(files.call("is_scanning")):
			# A new folder: Godot reads the project again and imports what it finds, in the next frames.
			files.call("scan")
		else:
			files.call("update_file", path)
			files.call("reimport_files", PackedStringArray([path]))
		reply["path"] = path
		reply["error"] = null
	return JSON.stringify(reply)


# #103 Engine Mesh preview (docs/design/point-sets-attributes.md): positions, normals and triangles in mesh space
# (Godot metres; axes 1,2,-3 as the Godot coordinate basis). At most 16384 vertices and triangles: a larger mesh
# sends every k-th triangle.
static func _handle_mesh(req: Dictionary, req_id: String) -> String:
	const LIMIT := 16384
	var path := str(req.get("path", ""))
	var reply := {"type": "asset_result", "requestId": req_id, "operation": "mesh", "path": path}
	var mesh: Mesh = load(path) as Mesh if ResourceLoader.exists(path) else null
	if mesh == null:
		reply["error"] = "Godot mesh not found: " + path
		return JSON.stringify(reply)
	var source_positions := PackedVector3Array()
	var source_normals := PackedVector3Array()
	var triangles := PackedInt32Array()
	for surface in mesh.get_surface_count():
		var arrays := mesh.surface_get_arrays(surface)
		var positions: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL] if arrays[Mesh.ARRAY_NORMAL] != null else PackedVector3Array()
		var first := source_positions.size()
		source_positions.append_array(positions)
		for i in positions.size():
			source_normals.append(normals[i] if normals.size() == positions.size() else Vector3.UP)
		var index_array: Variant = arrays[Mesh.ARRAY_INDEX]
		if index_array != null and (index_array as PackedInt32Array).size() > 0:
			for index in (index_array as PackedInt32Array):
				triangles.append(first + index)
		else:
			for i in positions.size() - positions.size() % 3:
				triangles.append(first + i)
	var count := triangles.size() / 3
	if count == 0:
		reply["error"] = "The mesh has no triangles: " + path
		return JSON.stringify(reply)
	var out_positions := PackedFloat32Array()
	var out_normals := PackedFloat32Array()
	var out_indices := PackedInt32Array()
	var stride := maxi(1, ceili(float(count) / LIMIT))
	while true:
		out_positions.clear()
		out_normals.clear()
		out_indices.clear()
		var remap := {}
		var t := 0
		while t < count:
			for k in 3:
				var source := triangles[t * 3 + k]
				if not remap.has(source):
					remap[source] = out_positions.size() / 3
					var p := source_positions[source]
					var n := source_normals[source]
					out_positions.append_array([p.x, p.y, p.z])
					out_normals.append_array([n.x, n.y, n.z])
				out_indices.append(remap[source])
			t += stride
		if out_positions.size() / 3 <= LIMIT:
			break
		stride += 1
	reply["axes"] = [1, 2, -3]
	reply["unitsPerMetre"] = 1
	reply["sourceTriangles"] = count
	reply["positions"] = Marshalls.raw_to_base64(out_positions.to_byte_array())
	reply["normals"] = Marshalls.raw_to_base64(out_normals.to_byte_array())
	reply["indices"] = Marshalls.raw_to_base64(out_indices.to_byte_array())
	reply["error"] = null
	return JSON.stringify(reply)


static func _handle_folders(req: Dictionary, req_id: String) -> String:
	var folder := str(req.get("folder", "")).strip_edges()
	var offset := maxi(0, int(req.get("offset", 0)))
	var limit := clampi(int(req.get("limit", 64)), 1, 64)
	var entries: Array = []
	if folder.is_empty():
		entries.append({"path": "res://", "name": "res://"})
	elif DirAccess.dir_exists_absolute(folder):
		var dir := DirAccess.open(folder)
		if dir != null:
			var subdirs := Array(dir.get_directories())
			subdirs.sort()
			for sub in subdirs:
				if sub.begins_with("."):
					continue
				var full: String = (folder.trim_suffix("/") + "/" + sub) if folder != "res://" else ("res://" + sub)
				entries.append({"path": full, "name": sub})
	var page := entries.slice(offset, mini(entries.size(), offset + limit))
	return JSON.stringify({
		"type": "asset_result",
		"requestId": req_id,
		"operation": "catalog",
		"folder": folder,
		"total": entries.size(),
		"offset": offset,
		"folders": page
	})


static func _handle_catalog(req: Dictionary, req_id: String) -> String:
	var folder := str(req.get("folder", "")).strip_edges()
	var query := str(req.get("query", "")).strip_edges().to_lower()
	var asset_class := str(req.get("assetClass", "")).strip_edges()
	var offset := maxi(0, int(req.get("offset", 0)))
	var limit := clampi(int(req.get("limit", 32)), 1, 64)
	var root := "res://" if folder.is_empty() else folder
	var matched: Array = []
	if DirAccess.dir_exists_absolute(root):
		_scan_dir(root, query, asset_class, matched)
	matched.sort_custom(func(a: Dictionary, b: Dictionary) -> bool: return str(a["path"]) < str(b["path"]))
	var page := matched.slice(offset, mini(matched.size(), offset + limit))
	return JSON.stringify({
		"type": "asset_result",
		"requestId": req_id,
		"operation": "catalog",
		"folder": folder,
		"pending": false,
		"total": matched.size(),
		"offset": offset,
		"assets": page
	})


static func _scan_dir(dir_path: String, query: String, asset_class: String, out: Array) -> void:
	if out.size() >= MAX_SCAN_ASSETS:
		return
	var dir := DirAccess.open(dir_path)
	if dir == null:
		return
	for file_name in dir.get_files():
		if out.size() >= MAX_SCAN_ASSETS:
			return
		if file_name.begins_with(".") or file_name.ends_with(".import") or file_name.ends_with(".uid"):
			continue
		var full: String = (dir_path.trim_suffix("/") + "/" + file_name) if dir_path != "res://" else ("res://" + file_name)
		var kind := _classify_extension(file_name.get_extension().to_lower())
		if kind.is_empty():
			continue
		if not asset_class.is_empty() and kind != asset_class:
			continue
		var display_name := file_name.get_basename()
		if not query.is_empty() and not display_name.to_lower().contains(query) and not full.to_lower().contains(query):
			continue
		out.append({
			"name": display_name,
			"path": full,
			"assetClass": kind,
			"engine": "Godot",
			"materials": []
		})
	for sub in dir.get_directories():
		if sub.begins_with("."):
			continue
		var next: String = (dir_path.trim_suffix("/") + "/" + sub) if dir_path != "res://" else ("res://" + sub)
		_scan_dir(next, query, asset_class, out)


static func _classify_extension(ext: String) -> String:
	match ext:
		"mesh", "obj", "glb", "gltf", "tscn", "scn":
			return "model"
		"png", "jpg", "jpeg", "webp", "exr", "svg":
			return "texture"
		"material", "tres":
			return "material"
		_:
			return ""


static func _handle_details(req: Dictionary, req_id: String) -> String:
	var path := str(req.get("path", ""))
	if not path.begins_with("res://") or not ResourceLoader.exists(path):
		return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "details", "error": "Godot resource not found: " + path})
	var res := ResourceLoader.load(path)
	if res == null:
		return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "details", "error": "Failed to load Godot resource: " + path})
	var kind := _classify_resource(res)
	if kind.is_empty():
		return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "details", "error": "Unsupported Godot resource type: " + path})
	var width := 0
	var height := 0
	var materials: Array = []
	if res is Texture2D:
		width = (res as Texture2D).get_width()
		height = (res as Texture2D).get_height()
	elif res is Material:
		materials.append(_build_material_slot(0, res as Material))
	elif res is Mesh:
		var mesh := res as Mesh
		for i in range(mini(mesh.get_surface_count(), 128)):
			var mat := mesh.surface_get_material(i)
			if mat != null:
				materials.append(_build_material_slot(i, mat))
	return JSON.stringify({
		"type": "asset_result",
		"requestId": req_id,
		"operation": "details",
		"asset": {
			"name": path.get_file().get_basename(),
			"path": path,
			"assetClass": kind,
			"engine": "Godot",
			"width": width,
			"height": height,
			"materials": materials
		}
	})


static func _handle_thumbnail(req: Dictionary, req_id: String) -> String:
	var path := str(req.get("path", ""))
	var size := clampi(int(req.get("size", 128)), 16, 256)
	if not path.begins_with("res://") or not ResourceLoader.exists(path):
		return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "thumbnail", "error": "Godot resource not found: " + path})
	var res := ResourceLoader.load(path)
	var image: Image = null
	if res is Texture2D:
		var tex_img := (res as Texture2D).get_image()
		if tex_img != null:
			image = tex_img.duplicate()
			image.convert(Image.FORMAT_RGBA8)
			image.resize(size, size, Image.INTERPOLATE_BILINEAR)
	if image == null:
		image = Image.create(size, size, false, Image.FORMAT_RGBA8)
		image.fill(Color(0.22, 0.25, 0.30, 1.0))
	var png := image.save_png_to_buffer()
	return JSON.stringify({
		"type": "asset_result",
		"requestId": req_id,
		"operation": "thumbnail",
		"path": path,
		"mime": "image/png",
		"width": size,
		"height": size,
		"imageBase64": Marshalls.raw_to_base64(png)
	})


static func _handle_project(req: Dictionary, req_id: String) -> String:
	var operation := str(req.get("operation", "status"))
	if operation == "register":
		if str(ProjectSettings.get_setting(PROJECT_ID_SETTING, "")).is_empty():
			ProjectSettings.set_setting(PROJECT_ID_SETTING, _generate_project_uuid())
			ProjectSettings.save()
	elif operation == "clear":
		ProjectSettings.set_setting(PROJECT_ID_SETTING, "")
		ProjectSettings.save()
	var pid := str(ProjectSettings.get_setting(PROJECT_ID_SETTING, ""))
	var state := "Unregistered" if pid.is_empty() else "Registered"
	return JSON.stringify({
		"type": "resource_identity_result",
		"requestId": req_id,
		"operation": operation,
		"status": state,
		"projectState": state,
		"project": {"engine": "Godot", "projectId": pid},
		"detail": ""
	})


static func _handle_probe(req: Dictionary, req_id: String) -> String:
	var pid := str(ProjectSettings.get_setting(PROJECT_ID_SETTING, ""))
	var binding: Dictionary = req.get("binding", {})
	var value := str(binding.get("value", ""))
	if pid.is_empty() or pid != str(req.get("projectId", "")):
		return _probe_reply(req_id, "probe", pid, "Offline", "", "Godot project identity is unregistered or mismatched.")
	if not value.begins_with("res://") or not ResourceLoader.exists(value):
		return _probe_reply(req_id, "probe", pid, "Missing", "", "Godot resource not found: " + value)
	var res := ResourceLoader.load(value)
	var kind := _classify_resource(res)
	if kind.is_empty():
		return _probe_reply(req_id, "probe", pid, "TypeMismatch", "", "Unsupported Godot resource type.")
	return _probe_reply(req_id, "probe", pid, "Resolved", kind, "")


static func _handle_schema(req: Dictionary, req_id: String) -> String:
	var pid := str(ProjectSettings.get_setting(PROJECT_ID_SETTING, ""))
	var binding: Dictionary = req.get("resourceBinding", {})
	var value := str(binding.get("value", ""))
	if pid.is_empty() or pid != str(req.get("projectId", "")):
		return _probe_reply(req_id, "schema", pid, "Offline", "", "Godot project identity is unregistered or mismatched.")
	var res := ResourceLoader.load(value) if value.begins_with("res://") and ResourceLoader.exists(value) else null
	if not res is ShaderMaterial:
		return _probe_reply(req_id, "schema", pid, "TypeMismatch", "", "Godot material schema requires a ShaderMaterial.")
	var mat := res as ShaderMaterial
	var params: Array = []
	if mat.shader != null:
		for prop in mat.shader.get_shader_uniform_list():
			var name := str(prop.get("name", ""))
			if not name.is_empty():
				params.append({"name": name, "kind": _uniform_kind(int(prop.get("type", 0)))})
	return JSON.stringify({
		"type": "resource_identity_result",
		"requestId": req_id,
		"operation": "schema",
		"status": "Resolved",
		"actualKind": "material",
		"project": {"engine": "Godot", "projectId": pid},
		"schemaJson": JSON.stringify({"parameters": params}),
		"detail": ""
	})


static func _handle_parameter_probe(req: Dictionary, req_id: String) -> String:
	var pid := str(ProjectSettings.get_setting(PROJECT_ID_SETTING, ""))
	var res_binding: Dictionary = req.get("resourceBinding", {})
	var param_binding: Dictionary = req.get("parameterBinding", {})
	var res_path := str(res_binding.get("value", ""))
	var res := ResourceLoader.load(res_path) if res_path.begins_with("res://") and ResourceLoader.exists(res_path) else null
	if not res is ShaderMaterial:
		return _probe_reply(req_id, "parameterProbe", pid, "Missing", "", "Target ShaderMaterial not found.")
	var mat := res as ShaderMaterial
	var p_parsed: Variant = JSON.parse_string(str(param_binding.get("value", "{}")))
	var param_name := str(p_parsed.get("name", "")) if p_parsed is Dictionary else ""
	if mat.shader != null:
		for prop in mat.shader.get_shader_uniform_list():
			if str(prop.get("name", "")) == param_name:
				return _probe_reply(req_id, "parameterProbe", pid, "Resolved", _uniform_kind(int(prop.get("type", 0))), "")
	return _probe_reply(req_id, "parameterProbe", pid, "Missing", "", "Shader uniform not found: " + param_name)


static func _probe_reply(req_id: String, op: String, pid: String, status: String, actual_kind: String, detail: String) -> String:
	return JSON.stringify({
		"type": "resource_identity_result",
		"requestId": req_id,
		"operation": op,
		"status": status,
		"actualKind": actual_kind,
		"project": {"engine": "Godot", "projectId": pid},
		"detail": detail
	})


static func _classify_resource(res: Resource) -> String:
	if res is Mesh or res is PackedScene:
		return "model"
	if res is Texture2D:
		return "texture"
	if res is Material:
		return "material"
	return ""


static func _build_material_slot(slot_idx: int, mat: Material) -> Dictionary:
	var params: Array = []
	if mat is ShaderMaterial:
		var sm := mat as ShaderMaterial
		if sm.shader != null:
			for prop in sm.shader.get_shader_uniform_list():
				var uname := str(prop.get("name", ""))
				if uname.is_empty():
					continue
				var uval: Variant = sm.get_shader_parameter(uname)
				if uval is float or uval is int:
					params.append({"name": uname, "kind": "scalar", "value": float(uval)})
				elif uval is Vector4:
					var v4 := uval as Vector4
					params.append({"name": uname, "kind": "vector", "value": [v4.x, v4.y, v4.z, v4.w]})
				elif uval is Color:
					var c := uval as Color
					params.append({"name": uname, "kind": "vector", "value": [c.r, c.g, c.b, c.a]})
				elif uval is Texture2D:
					var tpath := (uval as Texture2D).resource_path
					params.append({"name": uname, "kind": "texture", "value": null if tpath.is_empty() else tpath})
	return {
		"slot": slot_idx,
		"name": mat.resource_name if not mat.resource_name.is_empty() else "Material",
		"path": mat.resource_path if not mat.resource_path.is_empty() else "res://__InlineMaterial",
		"parameters": params
	}


static func _uniform_kind(t: int) -> String:
	match t:
		TYPE_FLOAT, TYPE_INT:
			return "scalar"
		TYPE_VECTOR4, TYPE_COLOR, TYPE_VECTOR3, TYPE_VECTOR2:
			return "vector"
		_:
			return "texture"


static func _generate_project_uuid() -> String:
	var crypto := Crypto.new()
	var bytes := crypto.generate_random_bytes(16)
	bytes[6] = (bytes[6] & 0x0f) | 0x40
	bytes[8] = (bytes[8] & 0x3f) | 0x80
	var hex := bytes.hex_encode()
	return "%s-%s-%s-%s-%s" % [hex.substr(0, 8), hex.substr(8, 4), hex.substr(12, 4), hex.substr(16, 4), hex.substr(20, 12)]


## The Godot resources a package names by res:// path (meshes, textures, materials), loaded and keyed
## by that path: the importer stores them, the dock preview binds them before it plays.
static func resolve_package_resources(bytes: PackedByteArray) -> Dictionary:
	var resolved: Dictionary = {}
	if not ClassDB.class_exists(&"LiberaFxEffect"):
		return resolved
	# Core lists them (#450): a name with a space or with Japanese letters too.
	for path: String in ClassDB.class_call_static(&"LiberaFxEffect", &"_package_resources", bytes):
		if path.begins_with("res://") and not resolved.has(path) and ResourceLoader.exists(path):
			var res := ResourceLoader.load(path)
			if res is Mesh or res is Texture2D or res is Material:
				resolved[path] = res
	return resolved


## Binds resolve_package_resources entries on an idle LiberaFxEffect.
static func bind_resources(player: Node, entries: Dictionary) -> void:
	for key in entries:
		var res: Variant = entries[key]
		if res is Mesh:
			player.call("set_mesh_binding", str(key), res)
		elif res is Texture2D:
			player.call("set_texture_binding", str(key), res)
		elif res is Material:
			player.call("set_material_binding", str(key), res)
