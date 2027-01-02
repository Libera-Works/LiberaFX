@tool
class_name LiberaFxPackage
extends Resource
## Imported compiled LIBERA FX package (.lfxp).

@export var package_bytes: PackedByteArray = PackedByteArray():
	set(value):
		package_bytes = value
		import_checked = false
		plan = null
		bound = null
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
## #589: the same for the package with its soft libraries (LiberaBoundPackage).
var bound: RefCounted = null


## #290: the soft library slot nobody has bound yet, by name, or "". An effect waits for it (LiberaFxEffect.STATE_LOADING).
func unbound_library() -> String:
	if not ClassDB.class_exists("LiberaLibraryResource"):
		return ""
	_bind_libraries()
	return bound.get_problem() if bound.get_waits() else ""


func _bind_libraries() -> void:
	bound = ClassDB.class_call_static("LiberaLibraryResource", "bind_package", package_bytes, import_checked, soft_libraries, bound)


## #244: the package bytes with each soft library slot reading its soft_libraries entry, or empty (bind_error says why)
## when a slot is unbound or its library does not fit. A package without soft libraries is returned as it is.
func bound_package_bytes() -> PackedByteArray:
	bind_error = ""
	if not ClassDB.class_exists("LiberaLibraryResource"):
		return package_bytes
	_bind_libraries()
	bind_error = bound.get_problem()
	return bound.get_bytes()
