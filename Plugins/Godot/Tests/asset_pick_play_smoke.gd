extends SceneTree

# #210 the end of the editor's asset pick: the package Export VFX wrote after a Godot model was picked in the Content
# window (CommentImageSmokeTests --asset-pick <dir>, AssetPick.godot.lfxp) is imported the way the .lfxp importer does it
# and played by a LiberaFxEffect node. The picked res:// mesh is found by the import, bound, and drawn.

const MESH_PATH = "res://asset_pick_rock.tres"
const PACKAGE_PATH = "res://AssetPick.godot.lfxp"


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	# A project without it: the import names what is missing (the others say it in the same words).
	var without: Variant = load("res://liberafx_resource_adapter.gd").call("missing_resources", PACKAGE_PATH, FileAccess.get_file_as_bytes(PACKAGE_PATH))
	if not check(without is Array and without.size() == 1 and without[0].contains(PACKAGE_PATH + " needs " + MESH_PATH + ", which does not exist in this project."),
			"The import says that the picked mesh is missing: %s" % [without]):
		return
	# The game project holds the mesh the editor picked.
	if not check(ResourceSaver.save(BoxMesh.new(), MESH_PATH) == OK, "Save the picked mesh"):
		return
	# What liberafx_import_plugin.gd's _import does (an EditorImportPlugin cannot be made outside the editor): the
	# package names Godot, and its res:// references are loaded into the LiberaFxPackage resource.
	var bytes := FileAccess.get_file_as_bytes(PACKAGE_PATH)
	if not check(bytes.size() >= 28 and bytes.slice(0, 4).get_string_from_ascii() == "LFXP", "AssetPick.godot.lfxp is a package"):
		return
	var length := bytes.decode_u32(24)
	if not check(bytes.slice(28, 28 + length).get_string_from_utf8() == "Godot", "The package was exported for Godot"):
		return
	var package: Resource = load("res://liberafx_package.gd").new()
	package.set("package_bytes", bytes)
	package.set("source_file", PACKAGE_PATH)
	package.set("auto_resolved_resources", load("res://liberafx_resource_adapter.gd").resolve_package_resources(bytes))
	if not check(load("res://liberafx_resource_adapter.gd").call("missing_resources", PACKAGE_PATH, bytes).is_empty(), "Nothing is missing now"):
		return
	var resolved: Dictionary = package.get("auto_resolved_resources")
	if not check(resolved.has(MESH_PATH) and resolved[MESH_PATH] is Mesh,
			"The import found the picked mesh: %s" % [resolved.keys()]):
		return
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	effect.autoplay = false
	effect.package = package
	root.add_child(effect)
	if not check(effect.play() == 0, "The effect plays the picked package"):
		return
	effect.set_process_internal(false)
	for seconds in [0.0, 0.5]:
		if not check(effect._advance(seconds) == 0, "The effect advances"):
			return
		var stats: Dictionary = effect.get_render_stats()
		if not check(stats.get("cpu_multimesh_batches", 0) == 1 and stats.get("cpu_multimesh_buffer_uploads", 0) > 0,
				"The picked mesh is drawn after %.1f s: %s" % [seconds, stats]):
			return
	effect.stop()
	effect.queue_free()
	DirAccess.remove_absolute(ProjectSettings.globalize_path(MESH_PATH))
	print("PASS: Godot imports and plays the package exported after an editor asset pick, drawing the picked mesh")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
