extends SceneTree

# #244 (docs/design/shared-libraries.md §5.3-5.4): soft Point Set library slots in Godot, without a GPU.
# - Bundle: liberafx_library_import.gd writes the bundle's library to the library folder (<Library>.<Output>.<id>.lfxpts)
#   and binds it; the saved LiberaFxPackage lists the .lfxpts as its dependency and loads it with the effect. A second
#   import reuses that file; a newer revision updates it.
# - Swap: a library of the same output from another library binds; a curve of the same output name is refused with why.
# - Reimport after a move: the uid of the library file the bundle wrote is recorded beside the bundle (#381); after the
#   file is moved, a reimport of a newer bundle updates it where it is and writes no second copy. A record that cannot be
#   read stops the import.
# - Scale: 256 packages bound to one library resource; one registration serves them all. With 1000 unrelated .lfxpts in
#   the library folder, importing one bundle or one .lfxp takes at most 2x as long as with none, plus 2 s.
# Fixtures: CommentImageSmokeTests --point-set-fixtures <dir> (gpu-point-set-library-soft.lfxbundle, -small/-curve.lfxpts).

const Libraries := preload("res://liberafx_library_import.gd")
const Record := preload("res://liberafx_import_record.gd")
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
	DirAccess.make_dir_recursive_absolute("res://effects") # the records are beside the bundles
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
	const SOURCE = "res://effects/fire.lfxbundle"
	var key := Libraries.slot_key(slots[0])
	var rows := Record.read(SOURCE, "libraries")
	if not check(rows.size() == 1 and Record.asset_path(rows.get(key, {})) == path, "The library is recorded: %s: %s" % [key, rows]):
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
	# #589: the next start finds what the first one bound.
	var first_bound: RefCounted = loaded.get("bound")
	if not check(loaded.call("bound_package_bytes") == bound and loaded.get("bound") == first_bound, "The next start binds nothing"):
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
	# Reimport after a move: the recorded file is updated where it is now; no second copy.
	var moved := folder.path_join("moved").path_join("MyShapes.lfxpts")
	DirAccess.make_dir_recursive_absolute(moved.get_base_dir())
	var id := ResourceUID.text_to_id(rows[key]["asset"])
	if not check(DirAccess.rename_absolute(path, moved) == OK and DirAccess.rename_absolute(path + ".uid", moved + ".uid") == OK,
			"Move the library"):
		return
	ResourceUID.set_id(id, moved)
	if not check(Record.asset_path(Record.read(SOURCE, "libraries")[key]) == moved, "The record follows the move"):
		return
	newer.encode_s64(at, revision + 2)
	for i in newer.size():
		newer_bundle[offset + i] = newer[i]
	var again := Libraries.extract_bundle(SOURCE, newer_bundle, folder)
	var moved_library: Resource = ResourceLoader.load(moved, "", ResourceLoader.CACHE_MODE_REPLACE)
	if not check(again["libraries"][0] == moved and not FileAccess.file_exists(path) and moved_library.get_library_revision() == revision + 2
			and Record.read(SOURCE, "libraries") == rows, "The reimport updates the moved file and writes no copy"):
		return
	var broken := FileAccess.open(Record.path_of(SOURCE), FileAccess.WRITE)
	broken.store_string("<<<<<<< a merge conflict")
	broken.close()
	print("The next errors are expected.")
	if not check(Libraries.extract_bundle(SOURCE, newer_bundle, folder).is_empty() and not FileAccess.file_exists(path), "A record that cannot be read stops the import"):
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
	if not check(scale(bundle, bytes), "Scale"):
		return
	remove_tree(folder)
	remove_tree("res://effects")
	print("PASS: Godot soft library slots (bundle, swap, scale)")
	quit(0)


# The importers' work for one bundle (extract, bind, save) and one .lfxp (bind its slots, save), 5 times each; the median.
func import_time(bundle: PackedByteArray, effect: PackedByteArray, folder: String, out_folder: String) -> float:
	var seconds: Array[float] = []
	for run in 5:
		var start := Time.get_ticks_usec()
		var extracted := Libraries.extract_bundle("res://effects/scale.lfxbundle", bundle, folder)
		var pkg: Resource = PackageScript.new()
		pkg.set("package_bytes", extracted["package"])
		pkg.set("soft_libraries", Libraries.bind("scale.lfxbundle", extracted["package"], {}, extracted["libraries"]))
		ResourceSaver.save(pkg, out_folder.path_join("bundle_%d.res" % run))
		var plain: Resource = PackageScript.new()
		plain.set("package_bytes", effect)
		plain.set("soft_libraries", Libraries.bind("scale.lfxp", effect, {Libraries.SLOT_OPTION % 0: extracted["libraries"][0]}, {}))
		ResourceSaver.save(plain, out_folder.path_join("plain_%d.res" % run))
		seconds.append((Time.get_ticks_usec() - start) / 1000000.0)
	seconds.sort()
	return seconds[2]


func scale(bundle: PackedByteArray, effect: PackedByteArray) -> bool:
	var root := "res://libera_scale_" + str(Time.get_ticks_usec())
	var folder := root.path_join("core")
	var out_folder := root.path_join("effects")
	DirAccess.make_dir_recursive_absolute(folder)
	DirAccess.make_dir_recursive_absolute(out_folder)
	var baseline := import_time(bundle, effect, folder, out_folder)
	var library := FileAccess.get_file_as_bytes("res://gpu-point-set-library-small.lfxpts")
	for index in 1000:
		var dummy := library.duplicate()
		dummy.encode_u32(8, index)
		dummy[23] = 0xd5
		var out := FileAccess.open(folder.path_join("Dummy.Sphere.%04d.lfxpts" % index), FileAccess.WRITE)
		out.store_buffer(dummy)
		out.close()
	var crowded := import_time(bundle, effect, folder, out_folder)
	print("LIBERA FX library scale: one bundle and one .lfxp import in %.4f s without, %.4f s with 1000 unrelated libraries." % [baseline, crowded])
	remove_tree(root)
	return crowded <= baseline * 2.0 + 2.0


func remove_tree(folder: String) -> void:
	for sub in DirAccess.get_directories_at(folder):
		remove_tree(folder.path_join(sub))
	for file in DirAccess.get_files_at(folder):
		DirAccess.remove_absolute(folder.path_join(file))
	DirAccess.remove_absolute(folder)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
