@tool
class_name LiberaFxPackage
extends Resource
## Imported compiled LIBERA FX package (.lfxp).

@export var package_bytes: PackedByteArray = PackedByteArray():
	set(value):
		package_bytes = value
		import_checked = false
		plan = null
## #652: the import has checked package_bytes, so a play leaves out the check of every byte of its libraries. Set by the import, after the bytes.
## #589: in a game this comes when Godot has loaded the package: a thread reads now what the first play will ask for, and this resource holds it.
@export_storage var import_checked := false:
	set(value):
		import_checked = value
		if value and not Engine.is_editor_hint() and ClassDB.class_exists("LiberaFxEffect"):
			plan = ClassDB.class_call_static("LiberaFxEffect", "_read_at_load", package_bytes)
@export var source_file: String = ""
@export var auto_resolved_resources: Dictionary = {}
@export var resource_overrides: Dictionary = {}
## #244: the library bound to each soft Point Set library slot (entry i = slot i; LiberaLibraryResource, .lfxpts).
## They are the package's dependencies, so Godot loads them with it. Set by the import (the .lfxbundle's libraries or the
## soft_libraries/slot_i import options).
@export var soft_libraries: Array[Resource] = []
## #357: the assets that show the effect's textures: {texture binding of the player: Texture2D}. Set by the import
## (liberafx_texture_assets.gd). They are the package's dependencies, so Godot loads and exports them with it.
@export var texture_assets: Dictionary = {}
## Why bound_package_bytes() returned nothing (the slot's library name, id and output).
var bind_error := ""
## #394: what was read from the package for its last play; the player sets it. Held here, the next play does not read it again.
var plan: RefCounted = null


## #290: the soft library slot nobody has bound yet, by name, or "". An effect waits for it (LiberaFxEffect.STATE_LOADING).
func unbound_library() -> String:
	if not ClassDB.class_exists("LiberaLibraryResource"):
		return ""
	var slots: Array = ClassDB.class_call_static("LiberaLibraryResource", "package_slots", package_bytes)
	for index in slots.size():
		if index >= soft_libraries.size() or soft_libraries[index] == null:
			return "The effect reads the soft Point Set library %s, which is not bound (soft_libraries[%d])." % [slots[index]["label"], index]
	return ""


## #244: the package bytes with each soft library slot reading its soft_libraries entry, or empty (bind_error says why)
## when a slot is unbound or its library does not fit. A package without soft libraries is returned as it is.
func bound_package_bytes() -> PackedByteArray:
	bind_error = ""
	if not ClassDB.class_exists("LiberaLibraryResource"):
		return package_bytes
	var slots: Array = ClassDB.class_call_static("LiberaLibraryResource", "package_slots", package_bytes)
	bind_error = unbound_library()
	if not bind_error.is_empty():
		return PackedByteArray()
	var bytes := package_bytes
	for index in slots.size():
		var library: Resource = soft_libraries[index]
		var next: PackedByteArray = library.bind_to(bytes, index)
		if next.is_empty():
			bind_error = library.fit_error(bytes, index)
			return PackedByteArray()
		bytes = next
	return bytes
