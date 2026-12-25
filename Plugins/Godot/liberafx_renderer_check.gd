@tool
extends RefCounted
## What the project's renderer cannot play of an effect, said when the effect is imported.

const METHOD_SETTING := "rendering/renderer/rendering_method"
const OWN := "this project's renderer"
const PHONES := "the renderer of Android and iOS exports"
const WEB := "the renderer of Web exports"


## Empty when the project plays the whole effect. textures: the import's texture_assets; a Procedural Texture that a file
## shows needs nothing of the renderer. whose: the places where the project uses Compatibility, as places() gives them.
static func problem(source_file: String, package_bytes: PackedByteArray, whose: PackedStringArray, textures: Dictionary) -> String:
	if whose.is_empty() or not ClassDB.class_exists(&"LiberaFxEffect"):
		return ""
	var parts: Dictionary = ClassDB.class_call_static(&"LiberaFxEffect", &"_parts_for_rendering_device", package_bytes, textures)
	var names := PackedStringArray()
	if parts["particles"]:
		names.append("GPU particles")
	if parts["fluids"]:
		names.append("fluids")
	if parts["post_process"]:
		names.append("post process")
	if parts["scene_depth"]:
		names.append("collisions with the scene (Collide Scene Depth)")
	var drawn: PackedStringArray = parts["textures"]
	if not drawn.is_empty():
		names.append("procedural textures (%s)" % ", ".join(drawn))
	if names.is_empty():
		return ""
	var last := names[names.size() - 1]
	names.remove_at(names.size() - 1)
	# A game in a browser has no other renderer to choose.
	var advice := "" if whose == PackedStringArray([WEB]) else " To play all of it, use Forward+ or Mobile (Project Settings > Rendering > Renderer)."
	return "LIBERA FX: %s: %s, Compatibility, cannot play its %s. %s%s" % [
		source_file, " and ".join(whose), last if names.is_empty() else "%s and %s" % [", ".join(names), last],
		"The other parts of the effect play." if drawn.is_empty() else "An effect with such a texture does not start there.", advice]


## Where the project uses Compatibility: everywhere, or only in exports for some platforms. platforms: those of its export presets.
## Web is Compatibility in every new project, so it counts only when the project is exported for it.
static func places(method: String, phones: String, web: String, platforms: PackedStringArray) -> PackedStringArray:
	if method == "gl_compatibility":
		return [OWN]
	var found := PackedStringArray()
	if phones == "gl_compatibility":
		found.append(PHONES)
	if web == "gl_compatibility" and platforms.has("Web"):
		found.append(WEB)
	return found


static func export_platforms() -> PackedStringArray:
	var found := PackedStringArray()
	var presets := ConfigFile.new()
	if presets.load("res://export_presets.cfg") == OK:
		for section in presets.get_sections():
			found.append(str(presets.get_value(section, "platform", "")))
	return found


static func warn(source_file: String, package_bytes: PackedByteArray, textures: Dictionary) -> void:
	var whose := places(str(ProjectSettings.get_setting(METHOD_SETTING, "")), str(ProjectSettings.get_setting(METHOD_SETTING + ".mobile", "")),
		str(ProjectSettings.get_setting(METHOD_SETTING + ".web", "")), export_platforms())
	var text := problem(source_file, package_bytes, whose, textures)
	if not text.is_empty():
		push_warning(text)
