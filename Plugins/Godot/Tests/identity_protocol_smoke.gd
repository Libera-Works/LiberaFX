extends SceneTree

# #608: the editor's questions about the project's identity, one material and its parameters. The requests are the editor's own:
# Tests/GodotIdentityTests.cs compares godot-identity.json with what the editor sends, and lets the editor read the replies.

const Adapter = preload("res://liberafx_resource_adapter.gd")
const SETTING := "liberafx/resource_identity/project_id"
const MARKER := "res://.godot/liberafx_project_identity.marker"
const MATERIAL := "res://identity_protocol_material.tres"
const OLD_ID := "11111111-2222-4333-8444-555555555555"

var project_file := FileAccess.get_file_as_bytes("res://project.godot")
var failed := false


func _initialize() -> void:
	# The dummy renderer of --headless has no default values of a shader.
	var shader := Shader.new()
	shader.code = """shader_type spatial;
uniform float strength : hint_range(0.0, 2.0) = 0.5;
uniform vec4 tint : source_color = vec4(0.25, 0.5, 0.75, 1.0);
uniform sampler2D picture;
uniform int steps = 3;
void fragment() { ALBEDO = tint.rgb * strength * texture(picture, UV).rgb * float(steps); }"""
	var material := ShaderMaterial.new()
	material.shader = shader
	check(ResourceSaver.save(material, MATERIAL) == OK, "Save the material")
	forget()
	run()
	# A project that an older version registered has an ID and no marker: the user decides, and the ID stays.
	ProjectSettings.set_setting(SETTING, OLD_ID)
	DirAccess.remove_absolute(ProjectSettings.globalize_path(MARKER))
	var old: Dictionary = ask({"type": "resource_identity_project", "operation": "initialize"})
	check(old["status"] == "QueryFailure" and old["project"]["projectId"] == OLD_ID, "Initialize does not replace an old ID")
	old = ask({"type": "resource_identity_project", "operation": "keep"})
	check(old["status"] == "Ready" and old["project"]["projectId"] == OLD_ID, "An old project keeps its ID: %s" % old)

	forget()
	DirAccess.remove_absolute(ProjectSettings.globalize_path(MATERIAL))
	var file := FileAccess.open("res://project.godot", FileAccess.WRITE)
	file.store_buffer(project_file)
	file.close()
	if not failed:
		print("PASS: Godot answers the editor's questions about the project")
	quit(1 if failed else 0)


func run() -> void:
	var written: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://godot-identity.json"))
	var first_id := ""
	for step: Dictionary in written["steps"]:
		if step["name"] == "clone":
			DirAccess.remove_absolute(ProjectSettings.globalize_path(MARKER))
		var id := str(ProjectSettings.get_setting(SETTING, ""))
		var request := JSON.stringify(step["request"]).replace(written["projectId"], id if not id.is_empty() else "none")
		var reply := Adapter.process_request(request)
		id = str(ProjectSettings.get_setting(SETTING, ""))
		if step["name"] == "registered":
			first_id = id
			check(FileAccess.get_file_as_string("res://project.godot").contains(id), "project.godot has the ID")
		elif step["name"] == "clone kept":
			check(id == first_id, "Keep does not change the ID")
		elif step["name"] == "forked":
			check(id != first_id, "Fork makes a new ID")
		var got: Variant = JSON.parse_string(reply if id.is_empty() else reply.replace(id, written["projectId"]))
		check(got == step["reply"], "%s:\n  got      %s\n  expected %s" % [step["name"], got, step["reply"]])


func ask(request: Dictionary) -> Dictionary:
	request["requestId"] = "7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182"
	return JSON.parse_string(Adapter.process_request(JSON.stringify(request)))


func forget() -> void:
	ProjectSettings.set_setting(SETTING, null)
	DirAccess.remove_absolute(ProjectSettings.globalize_path(MARKER))


func check(condition: bool, label: String) -> void:
	if not condition:
		failed = true
		push_error("FAIL: " + label)
