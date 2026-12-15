@tool
extends RefCounted
## #244 (docs/design/shared-libraries.md §5.3-5.4): soft Point Set library slots of an imported effect.
## An effect that reads a library softly has one slot per library Point Set Output. The imported LiberaFxPackage holds
## one LiberaLibraryResource (.lfxpts) per slot in soft_libraries, so Godot loads them with the effect (they are its
## dependencies). Any library with the slot's output name and point kind fits; one that does not is refused with why.
## A .lfxbundle carries the effect and its libraries: each library is written once to the project's library folder
## (Project Settings > Libera Fx > Import > Library Folder; empty: the bundle's folder) as <Library>.<Output>.<id>.lfxpts,
## reused when that file already holds the same or a newer revision, and bound to its slot. Nothing is searched.

const LIBRARY_FOLDER_SETTING := "libera_fx/import/library_folder"
const SLOT_OPTION := "soft_libraries/slot_%d"


static func available() -> bool:
	return ClassDB.class_exists("LiberaLibraryResource")


## The package's soft library slots: {name, id, output, point_kind, label, registered} each.
static func slots(package_bytes: PackedByteArray) -> Array:
	if not available():
		return []
	return ClassDB.class_call_static("LiberaLibraryResource", "package_slots", package_bytes)


## One import option per slot: the .lfxpts to bind (a bundle's own library when empty).
static func slot_options(package_bytes: PackedByteArray) -> Array[Dictionary]:
	var options: Array[Dictionary] = []
	var index := 0
	for slot in slots(package_bytes):
		options.append({"name": SLOT_OPTION % index, "default_value": "", "property_hint": PROPERTY_HINT_FILE,
			"hint_string": "*.lfxpts"})
		index += 1
	return options


## Binds each slot: the import option when set, else the bundled library. Returns soft_libraries (null = unbound) and
## reports every slot left unbound or refused, naming the library, its id and output.
static func bind(source_file: String, package_bytes: PackedByteArray, options: Dictionary, bundled: Dictionary) -> Array[Resource]:
	var bound: Array[Resource] = []
	var index := 0
	for slot in slots(package_bytes):
		var path := str(options.get(SLOT_OPTION % index, ""))
		if path.is_empty():
			path = str(bundled.get(index, ""))
		var library: Resource = null
		if not path.is_empty():
			library = ResourceLoader.load(path, "", ResourceLoader.CACHE_MODE_REPLACE)
		if library == null:
			push_warning("LIBERA FX: %s reads the soft Point Set library %s, which is not bound: import the effect's .lfxbundle or set %s in its import settings. It waits (NOT_READY) until then."
				% [source_file, slot["label"], SLOT_OPTION % index])
		else:
			var refused: String = library.fit_error(package_bytes, index)
			if not refused.is_empty():
				push_error("LIBERA FX: %s: %s" % [source_file, refused])
				library = null
		bound.append(library)
		index += 1
	return bound


## Writes the bundle's libraries to the library folder (one file per library output, reused or updated by revision) and
## returns {"package": effect bytes, "libraries": {slot: path}}; {} when the bundle is not valid.
static func extract_bundle(source_file: String, bundle_bytes: PackedByteArray, library_folder := "") -> Dictionary:
	if not available():
		push_error("LIBERA FX: the extension is not loaded; cannot import %s." % source_file)
		return {}
	var files: Array = ClassDB.class_call_static("LiberaLibraryResource", "read_bundle", bundle_bytes)
	if files.is_empty():
		push_error("LIBERA FX: %s is not a valid .lfxbundle." % source_file)
		return {}
	var folder := library_folder
	if folder.is_empty():
		folder = str(ProjectSettings.get_setting(LIBRARY_FOLDER_SETTING, ""))
	if folder.is_empty():
		folder = source_file.get_base_dir()
	DirAccess.make_dir_recursive_absolute(folder)
	var libraries := {}
	for file in files:
		if int(file["kind"]) != 2:
			continue
		var bytes: PackedByteArray = file["bytes"]
		var incoming: Resource = ClassDB.instantiate("LiberaLibraryResource")
		if incoming.set_data(bytes) != 0:
			push_error("LIBERA FX: %s: %s is not a valid .lfxpts library." % [source_file, file["name"]])
			continue
		var path := folder.path_join(str(file["name"]))
		var write := true
		var existed := FileAccess.file_exists(path)
		if existed:
			# Only this one file is checked: the same library (same id) of the same or a newer revision stays.
			var existing: Resource = ClassDB.instantiate("LiberaLibraryResource")
			if existing.set_data(FileAccess.get_file_as_bytes(path)) == 0:
				if existing.get_library_id() != incoming.get_library_id():
					push_error("LIBERA FX: %s: %s holds another library (%s); '%s' (%s) is not imported."
						% [source_file, path, existing.get_library_id(), incoming.get_library_name(), incoming.get_library_id()])
					continue
				write = existing.get_library_revision() < incoming.get_library_revision()
		if write:
			var out := FileAccess.open(path, FileAccess.WRITE)
			if out == null:
				push_error("LIBERA FX: cannot write %s." % path)
				continue
			out.store_buffer(bytes)
			out.close()
			print("LIBERA FX: %s the library '%s' (%s) at %s." % ["Updated" if existed else "Wrote",
				incoming.get_library_name(), incoming.get_library_id(), path])
		libraries[int(file["slot"])] = path
	return {"package": files[0]["bytes"], "libraries": libraries}
