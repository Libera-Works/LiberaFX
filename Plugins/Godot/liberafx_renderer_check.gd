@tool
extends RefCounted
## What the project's renderer cannot play of an effect, said when the effect is imported.

const METHOD_SETTING := "rendering/renderer/rendering_method"


## Empty when the project plays the whole effect. textures: the import's texture_assets; a Procedural Texture that a file
## shows needs nothing of the renderer.
static func problem(source_file: String, package_bytes: PackedByteArray, method: String, textures: Dictionary) -> String:
	if method != "gl_compatibility" or not ClassDB.class_exists(&"LiberaFxEffect"):
		return ""
	var parts: Dictionary = ClassDB.class_call_static(&"LiberaFxEffect", &"_parts_for_rendering_device", package_bytes, textures)
	var names := PackedStringArray()
	if parts["particles"]:
		names.append("GPU particles")
	if parts["fluids"]:
		names.append("fluids")
	var drawn: PackedStringArray = parts["textures"]
	if not drawn.is_empty():
		names.append("procedural textures (%s)" % ", ".join(drawn))
	if names.is_empty():
		return ""
	return "LIBERA FX: %s: this project's renderer, Compatibility, cannot play its %s. %s To play all of it, use Forward+ or Mobile (Project Settings > Rendering > Renderer)." % [
		source_file, " and ".join(names) if names.size() < 3 else "%s, %s and %s" % [names[0], names[1], names[2]],
		"The other parts of the effect play." if drawn.is_empty() else "An effect with such a texture does not start there."]


static func warn(source_file: String, package_bytes: PackedByteArray, textures: Dictionary) -> void:
	var text := problem(source_file, package_bytes, str(ProjectSettings.get_setting(METHOD_SETTING, "")), textures)
	if not text.is_empty():
		push_warning(text)
