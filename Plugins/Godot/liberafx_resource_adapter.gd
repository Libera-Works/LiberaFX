extends RefCounted
## Handles Content Window asset browsing and Resource Identity queries over res://.

const PROJECT_ID_SETTING := "liberafx/resource_identity/project_id"
const MAX_SCAN_ASSETS := 1024
const ASSET_FORMAT := "godot.res-path.v1"
const PARAMETER_FORMAT := "godot.shader-parameter.v1"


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
		"resource_identity_project":
			return _handle_project(req, req_id)
		"resource_identity_probe":
			return _handle_probe(req, req_id)
		"resource_identity_schema":
			return _handle_schema(req, req_id)
		_:
			return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "invalid", "error": "Unsupported request type."})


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


# Godot's editor draws the picture of a mesh, a material or a scene in the background and keeps it. The editor of LIBERA FX
# asks again while the reply says "pending".
class Thumbnails extends RefCounted:
	var found := {} # path -> Image, or null while Godot draws it
	var failed := {}

	func image_of(path: String) -> Image:
		if not found.has(path) and Engine.is_editor_hint():
			found[path] = null
			Engine.get_singleton("EditorInterface").get_resource_previewer().queue_resource_preview(path, self, "_arrived", null)
		return found.get(path)

	func is_pending(path: String) -> bool:
		return found.has(path) and found[path] == null and not failed.has(path)

	# One picture is given out once: a later request shows the asset as it is then.
	func forget(path: String) -> void:
		found.erase(path)
		failed.erase(path)

	func _arrived(path: String, preview: Texture2D, _small: Texture2D, _data: Variant) -> void:
		if preview == null:
			failed[path] = true
		else:
			found[path] = preview.get_image()


static var _thumbnails := Thumbnails.new()


static func _handle_thumbnail(req: Dictionary, req_id: String) -> String:
	var path := str(req.get("path", ""))
	var size := clampi(int(req.get("size", 128)), 16, 256)
	if not path.begins_with("res://") or not ResourceLoader.exists(path):
		return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "thumbnail", "error": "Godot resource not found: " + path})
	var res := ResourceLoader.load(path)
	var image: Image = (res as Texture2D).get_image() if res is Texture2D else _thumbnails.image_of(path)
	if image == null:
		if _thumbnails.is_pending(path):
			return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "thumbnail", "path": path, "pending": true})
		_thumbnails.forget(path)
		return JSON.stringify({"type": "asset_result", "requestId": req_id, "operation": "thumbnail", "error": "Godot has no picture of " + path})
	_thumbnails.forget(path)
	image = image.duplicate()
	if image.is_compressed():
		image.decompress()
	image.convert(Image.FORMAT_RGBA8)
	image.resize(size, size, Image.INTERPOLATE_BILINEAR)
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


# ---- The project's identity: operations and states as in Unity and Unreal (docs/resource-identity.txt) ----

# The project's ID is saved in project.godot, and this copy of the project repeats it in a file beside Godot's cache. A project
# without that file may be a clone, and the user decides (keep or fork). Returns [state, id].
static func _project_state() -> Array:
	var id := str(ProjectSettings.get_setting(PROJECT_ID_SETTING, "")).to_lower()
	if not _is_uuid(id):
		return ["Unregistered", ""]
	if not FileAccess.file_exists(_marker_path()):
		return ["CloneDecisionRequired", id]
	var file := FileAccess.open(_marker_path(), FileAccess.READ)
	if file == null:
		return ["QueryFailure", id]
	return ["Ready" if file.get_as_text().strip_edges().to_lower() == id else "CloneDecisionRequired", id]


static func _marker_path() -> String:
	var hidden := bool(ProjectSettings.get_setting("application/config/use_hidden_project_data_directory", true))
	return "res://%s/liberafx_project_identity.marker" % (".godot" if hidden else "godot")


static func _is_uuid(text: String) -> bool:
	var pattern := RegEx.create_from_string("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$")
	return pattern.search(text) != null and text != "00000000-0000-0000-0000-000000000000"


# "" or why the ID could not be saved; then the project has the ID it had.
static func _save_new_id() -> String:
	var before: Variant = ProjectSettings.get_setting(PROJECT_ID_SETTING, null)
	var id := _generate_project_uuid()
	ProjectSettings.set_setting(PROJECT_ID_SETTING, id)
	if ProjectSettings.save() != OK:
		ProjectSettings.set_setting(PROJECT_ID_SETTING, before)
		return "Could not save the project identity in project.godot."
	return _write_marker(id)


static func _write_marker(id: String) -> String:
	DirAccess.make_dir_recursive_absolute(ProjectSettings.globalize_path(_marker_path().get_base_dir()))
	var file := FileAccess.open(_marker_path(), FileAccess.WRITE)
	if file == null or not file.store_string(id):
		return "Could not write the local project marker."
	return ""


static func _handle_project(req: Dictionary, req_id: String) -> String:
	var operation := str(req.get("operation", "status"))
	var before := _project_state()
	var detail := ""
	match operation:
		"status":
			pass
		"initialize":
			detail = _save_new_id() if before[0] == "Unregistered" else "Project identity already exists."
		"keep":
			detail = _write_marker(before[1]) if before[0] == "CloneDecisionRequired" \
					else "Project identity is not awaiting a clone-policy decision."
		"fork":
			detail = _save_new_id() if before[0] != "Unregistered" else "Project identity is missing."
		_:
			detail = "Unsupported project identity operation."
	return _identity_reply(req_id, operation, str(_project_state()[0]) if detail.is_empty() else "QueryFailure", "", detail)


# One asset, or with a parameterBinding one parameter of a material.
static func _handle_probe(req: Dictionary, req_id: String) -> String:
	var parameter: Variant = req.get("parameterBinding")
	var found := _find_asset(req, "resourceBinding" if parameter is Dictionary else "binding")
	if found[0] != "Resolved" or not parameter is Dictionary:
		return _identity_reply(req_id, "probe", found[0], found[1], found[2])
	var value: Variant = JSON.parse_string(str(parameter.get("value", "")))
	if parameter.get("format") != PARAMETER_FORMAT or not value is Dictionary or str(value.get("name", "")).is_empty() \
			or value.get("association") != 2.0 or value.get("index") != -1.0:
		return _identity_reply(req_id, "probe", "QueryFailure", "", "Malformed or unsupported Godot shader parameter binding.")
	if not found[3] is ShaderMaterial or found[3].shader == null:
		return _identity_reply(req_id, "probe", "TypeMismatch", "", "The registered resource is not a Godot ShaderMaterial.")
	for uniform in found[3].shader.get_shader_uniform_list():
		if str(uniform["name"]) == str(value["name"]):
			var kind := _uniform_kind(uniform)
			return _identity_reply(req_id, "probe", "TypeMismatch" if kind.is_empty() else "Resolved", kind,
					"The shader parameter type is unsupported." if kind.is_empty() else "")
	return _identity_reply(req_id, "probe", "Missing", "", "The registered shader parameter no longer exists.")


static func _handle_schema(req: Dictionary, req_id: String) -> String:
	var found := _find_asset(req, "resourceBinding")
	if found[0] != "Resolved":
		return _identity_reply(req_id, "schema", found[0], found[1], found[2])
	if not found[3] is ShaderMaterial or found[3].shader == null:
		return _identity_reply(req_id, "schema", "TypeMismatch", found[1], "Godot material schema requires a ShaderMaterial.")
	var shader: Shader = found[3].shader
	var parameters: Array = []
	for uniform in shader.get_shader_uniform_list():
		var kind := _uniform_kind(uniform)
		if kind.is_empty() or parameters.size() >= 256:
			continue
		var value: Variant = RenderingServer.shader_get_parameter_default(shader.get_rid(), uniform["name"])
		var parameter := {"name": str(uniform["name"]), "kind": kind, "association": 2, "index": -1, "defaultValueJson": "null"}
		if kind == "scalar":
			parameter["defaultValueJson"] = JSON.stringify(float(value) if value is float else 0.0)
			if int(uniform["hint"]) == PROPERTY_HINT_RANGE:
				var limits := str(uniform["hint_string"]).split(",")
				parameter["minimumJson"] = JSON.stringify(limits[0].to_float())
				parameter["maximumJson"] = JSON.stringify(limits[1].to_float())
		elif kind == "vector":
			var lanes := [0.0, 0.0, 0.0, 0.0]
			if value is Color or value is Vector4:
				lanes = [value[0], value[1], value[2], value[3]]
			parameter["defaultValueJson"] = JSON.stringify(lanes)
		parameters.append(parameter)
	return _identity_reply(req_id, "schema", "Resolved", "material", "", parameters)


# [status, kind, detail, resource] of a binding of the project that the request names.
static func _find_asset(req: Dictionary, field: String) -> Array:
	var state := _project_state()
	if state[0] != "Ready" or state[1] != str(req.get("projectId", "")).to_lower():
		return ["Offline", "", "Selected Godot project identity is not ready in this editor.", null]
	var binding: Variant = req.get(field)
	var path := str(binding.get("value", "")) if binding is Dictionary else ""
	if not binding is Dictionary or binding.get("format") != ASSET_FORMAT or not path.begins_with("res://"):
		return ["QueryFailure", "", "Unsupported or malformed Godot asset binding.", null]
	if not ResourceLoader.exists(path):
		return ["Missing", "", "Godot resource not found: " + path, null]
	var resource := ResourceLoader.load(path)
	if resource == null:
		return ["QueryFailure", "", "Godot could not load: " + path, null]
	var kind := _classify_resource(resource)
	if kind.is_empty():
		return ["TypeMismatch", "", "Unsupported Godot resource type.", null]
	return ["Resolved", kind, "", resource]


static func _identity_reply(req_id: String, operation: String, status: String, actual_kind: String, detail: String,
		parameters: Array = []) -> String:
	var state := _project_state()
	return JSON.stringify({
		"type": "resource_identity_result",
		"requestId": req_id,
		"operation": operation,
		"status": status,
		"projectState": state[0],
		"project": {"engine": "Godot", "projectId": state[1]},
		"actualKind": actual_kind,
		"detail": detail,
		"parameters": parameters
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


# The uniforms that a model draw can set (LiberaFxGodotRenderConfig.cpp); "" for the others.
static func _uniform_kind(uniform: Dictionary) -> String:
	match int(uniform["type"]):
		TYPE_FLOAT:
			return "scalar"
		TYPE_VECTOR4, TYPE_COLOR:
			return "vector"
		TYPE_OBJECT:
			return "texture" if str(uniform["hint_string"]).get_slice(",", 0) == "Texture2D" else ""
	return ""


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


## What the import says about the resources that the package names and the project does not have, a text for each (#647).
static func missing_resources(source_file: String, bytes: PackedByteArray) -> Array[String]:
	var texts: Array[String] = []
	if not ClassDB.class_exists(&"LiberaFxEffect"):
		return texts
	for path: String in ClassDB.class_call_static(&"LiberaFxEffect", &"_package_resources", bytes):
		# A file that is there and has not been imported yet is no fault.
		if path.begins_with("res://") and not ResourceLoader.exists(path) and not FileAccess.file_exists(path):
			texts.append("%s needs %s, which does not exist in this project. Restore it, export the effect for this project again, or bind another one in a script." % [source_file, path])
	return texts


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
