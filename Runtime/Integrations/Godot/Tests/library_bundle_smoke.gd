extends SceneTree

# #244 (docs/design/shared-libraries.md §5.3-5.4): soft Point Set library slots in Godot, without a GPU.
# - Bundle: liberafx_library_import.gd writes the bundle's library to the library folder (<Library>.<Output>.<id>.lfxpts)
#   and binds it; the saved LiberaFxPackage lists the .lfxpts as its dependency and loads it with the effect. A second
#   import reuses that file; a newer revision updates it.
# - Swap: a library of the same output from another library binds; a curve of the same output name is refused with why.
# - Scale: 256 packages bound to one library resource; one registration serves them all.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir> (gpu-point-set-library-soft.lfxbundle, -small/-curve.lfxpts).

const Libraries := preload("res://liberafx_library_import.gd")
const PackageScript := preload("res://liberafx_package.gd")


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var bundle := FileAccess.get_file_as_bytes("res://gpu-point-set-library-soft.lfxbundle")
	var folder := "res://libera_core_" + str(Time.get_ticks_usec())
	var extracted := Libraries.extract_bundle("res://effects/fire.lfxbundle", bundle, folder)
	if not check(not extracted.is_empty() and extracted["libraries"].size() == 1, "The bundle extracts one library"):
		return
	var bytes: PackedByteArray = extracted["package"]
	var path: String = extracted["libraries"][0]
	if not check(path.begins_with(folder + "/Shapes.Sphere.") and path.ends_with(".lfxpts") and FileAccess.file_exists(path),
			"The library is in the library folder: " + path):
		return
	var slots: Array = ClassDB.class_call_static("LiberaLibraryResource", "package_slots", bytes)
	if not check(slots.size() == 1 and str(slots[0]["label"]).begins_with("'Shapes' (") and slots[0]["output"] == "Sphere",
			"One slot, named: " + str(slots)):
		return
	var pkg: Resource = PackageScript.new()
	pkg.set("package_bytes", bytes)
	pkg.set("soft_libraries", Libraries.bind("fire.lfxbundle", bytes, {}, extracted["libraries"]))
	if not check(pkg.get("soft_libraries")[0] != null, "The bundled library is bound"):
		return
	var saved := folder.path_join("fire.res")
	if not check(ResourceSaver.save(pkg, saved) == OK, "Package saved"):
		return
	var dependencies := ResourceLoader.get_dependencies(saved)
	if not check(str(dependencies).contains(path.get_file()), "The .lfxpts is the package's dependency: " + str(dependencies)):
		return
	var loaded: Resource = ResourceLoader.load(saved, "", ResourceLoader.CACHE_MODE_REPLACE)
	var bound: PackedByteArray = loaded.call("bound_package_bytes")
	if not check(loaded.get("soft_libraries")[0] != null and loaded.get("soft_libraries")[0].is_registered() and not bound.is_empty(),
			"The library loads with the effect and binds: " + str(loaded.get("bind_error"))):
		return
	# Reimport: the same file is reused (one file checked); a newer revision updates it.
	var stamp := FileAccess.get_modified_time(path)
	Libraries.extract_bundle("res://effects/smoke.lfxbundle", bundle, folder)
	if not check(FileAccess.get_modified_time(path) == stamp, "The same revision is reused"):
		return
	var files: Array = ClassDB.class_call_static("LiberaLibraryResource", "read_bundle", bundle)
	var library_bytes: PackedByteArray = files[1]["bytes"]
	var at := 24
	for text in 2:
		at += 4 + library_bytes.decode_u32(at)
	at += 4
	var revision := library_bytes.decode_s64(at)
	var newer := library_bytes.duplicate()
	newer.encode_s64(at, revision + 1)
	var newer_bundle := bundle.duplicate()
	var offset := bundle.size() - library_bytes.size()
	for i in newer.size():
		newer_bundle[offset + i] = newer[i]
	Libraries.extract_bundle("res://effects/spark.lfxbundle", newer_bundle, folder)
	var updated: Resource = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)
	if not check(updated.get_library_revision() == revision + 1, "A newer revision updates the file: %d -> %d, file %d" % [revision, updated.get_library_revision(), FileAccess.get_file_as_bytes(path).decode_s64(at)]):
		return
	# Swap and refusal.
	var small: Resource = load("res://gpu-point-set-library-small.lfxpts")
	var curve: Resource = load("res://gpu-point-set-library-curve.lfxpts")
	if not check(small.fit_error(bytes, 0).is_empty() and not small.bind_to(bytes, 0).is_empty(), "A library of the same output fits"):
		return
	var why: String = curve.fit_error(bytes, 0)
	if not check(curve.bind_to(bytes, 0).is_empty() and why.contains("a curve") and why.contains("'Shapes' ("), "A curve is refused: " + why):
		return
	pkg.set("soft_libraries", Array([curve], TYPE_OBJECT, "Resource", null))
	if not check(pkg.call("bound_package_bytes").is_empty() and str(pkg.get("bind_error")).contains("a curve"), "The package refuses it too"):
		return
	pkg.set("soft_libraries", Array([], TYPE_OBJECT, "Resource", null))
	if not check(pkg.call("bound_package_bytes").is_empty() and str(pkg.get("bind_error")).contains("not bound"), "Unbound is named"):
		return
	# Scale: many packages share one library resource.
	var shared: Resource = loaded.get("soft_libraries")[0]
	var ready := 0
	for index in 256:
		var each: Resource = PackageScript.new()
		each.set("package_bytes", bytes)
		each.set("soft_libraries", Array([shared], TYPE_OBJECT, "Resource", null))
		var each_bound: PackedByteArray = each.call("bound_package_bytes")
		var each_slots: Array = ClassDB.class_call_static("LiberaLibraryResource", "package_slots", each_bound)
		if not each_bound.is_empty() and each_slots[0]["registered"]:
			ready += 1
	if not check(ready == 256, "Every package binds the shared library: " + str(ready)):
		return
	for file in DirAccess.get_files_at(folder):
		DirAccess.remove_absolute(folder.path_join(file))
	DirAccess.remove_absolute(folder)
	print("PASS: Godot soft library slots (bundle, swap, scale)")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
