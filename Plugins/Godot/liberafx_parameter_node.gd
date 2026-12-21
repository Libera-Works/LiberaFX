@tool
class_name LiberaParameterNode
extends VisualShaderNodeCustom
## The Visual Shader node "Libera Parameter" (#300): one of the values a LIBERA FX Sprite or Model Renderer gives each
## instance, its default where the draw does not pass it. A vertex node: carry the value to fragment() in a varying.
## The pick list is read from the generated files, shaders/params/parameters.gdshaderinc (libera.params/...) and
## res://liberafx/params/<owner>.gdshaderinc (the project's, written by LiberaFxConverter parameters --plugin godot).
## An option's place in the list is the parameter's channel, so a list that grows does not move a node's choice.

const LIBERA_FILE := "res://addons/liberafx/shaders/params/parameters.gdshaderinc"
const PROJECT_FOLDER := "res://liberafx/params"
const PORTS: PackedStringArray = ["value", "x", "y", "z", "w"]

## What the node reads, kept with the shader: the choice is an index, and this says which parameter it was made for.
@export_storage var parameter_name := ""
@export_storage var parameter_index := -1
## The files the shader needs, so an export takes them along.
@export_storage var includes: Array[ShaderInclude] = []


func _get_name() -> String:
	return "Libera Parameter"


func _get_category() -> String:
	return "LIBERA FX"


func _get_description() -> String:
	return "A value a LIBERA FX renderer gives each instance (Render Output > Material Parameters). Vertex only: carry it to the fragment function in a varying."


func _get_return_icon_type() -> PortType:
	return PORT_TYPE_VECTOR_4D


func _is_available(mode: Shader.Mode, type: VisualShader.Type) -> bool:
	return mode == Shader.MODE_SPATIAL and type == VisualShader.TYPE_VERTEX


func _get_input_port_count() -> int:
	return 0


func _get_output_port_count() -> int:
	return PORTS.size()


func _get_output_port_name(port: int) -> String:
	return PORTS[port]


func _get_output_port_type(port: int) -> PortType:
	return PORT_TYPE_VECTOR_4D if port == 0 else PORT_TYPE_SCALAR


func _get_property_count() -> int:
	return 1


func _get_property_name(_index: int) -> String:
	return "Parameter"


func _get_property_default_index(_index: int) -> int:
	return 0


func _get_property_options(_index: int) -> PackedStringArray:
	var names := _names()
	var last := 0
	for place: int in names:
		last = maxi(last, place)
	var options := PackedStringArray()
	for place in last + 1:
		options.append(names.get(place, "(no parameter in channel %d)" % (place * 4)))
	return options


func _get_global_code(_mode: Shader.Mode) -> String:
	var code := ""
	for file in _files():
		code += "#include \"%s\"\n" % file
	return code


func _get_code(_input: Array[String], output: Array[String], _mode: Shader.Mode, _type: VisualShader.Type) -> String:
	var place := get_option_index(0)
	var name: String = _names().get(place, "")
	if place != parameter_index: # chosen in the editor
		parameter_index = place
		parameter_name = name if not name.is_empty() else "channel %d" % (place * 4)
		includes.assign(_files().map(func(file: String) -> Resource: return load(file)))
	if name.is_empty() or name != parameter_name:
		# The list changed since: say so, rather than draw another parameter's values.
		return "\n#error \"Libera Parameter: the project has no material parameter %s any more; choose another\"\n" % parameter_name
	return "%s = LIBERA_PARAMETER(%s);\n%s = %s.x;\n%s = %s.y;\n%s = %s.z;\n%s = %s.w;\n" % [output[0],
		name.replace(".params/", "_"), output[1], output[0], output[2], output[0], output[3], output[0], output[4], output[0]]


## The generated files, LIBERA FX's first.
static func _files() -> Array:
	var files := [LIBERA_FILE]
	if DirAccess.dir_exists_absolute(PROJECT_FOLDER):
		for file in DirAccess.get_files_at(PROJECT_FOLDER):
			if file.ends_with(".gdshaderinc"):
				files.append(PROJECT_FOLDER.path_join(file))
	return files


## The parameters by place (first channel / 4).
static func _names() -> Dictionary:
	var names := {}
	for file: String in _files():
		for line in FileAccess.get_file_as_string(file).split("\n"):
			if not line.begins_with("#define LIBERA_CHANNEL_"):
				continue
			var words := line.strip_edges().split(" ", false)
			var owner := file.get_file().get_basename() if file != LIBERA_FILE else "libera"
			var name := words[1].trim_prefix("LIBERA_CHANNEL_%s_" % owner)
			if words.size() == 3 and name != words[1]:
				names.get_or_add(words[2].to_int() / 4, "%s.params/%s" % [owner, name])
	return names
