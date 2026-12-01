extends SceneTree

# Explicitly isolated negative real-material admission check. A caller-set bool
# does not establish an asset authority or in-flight GPU lifetime.
func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	if OS.get_environment("LIBERAFX_CPU_RIBBON_ISOLATED") != "1":
		print("SKIP: isolated private CPU Ribbon project required")
		quit(77)
		return
	var package_path := OS.get_environment("LIBERAFX_CPU_RIBBON_PACKAGE")
	var material_path := OS.get_environment("LIBERAFX_CPU_RIBBON_MATERIAL")
	var project := OS.get_environment("LIBERAFX_CPU_RIBBON_PROJECT_HEX").hex_decode()
	var resource := OS.get_environment("LIBERAFX_CPU_RIBBON_RESOURCE_HEX").hex_decode()
	if package_path.is_empty() or material_path.is_empty() or project.size() != 16 or resource.size() != 16:
		print("SKIP: private package, material and canonical UUID bytes required")
		quit(77)
		return
	var bytes := FileAccess.get_file_as_bytes(package_path)
	var material := load(material_path) as ShaderMaterial
	if bytes.is_empty() or material == null:
		push_error("Cannot load private package or test material.")
		quit(1)
		return
	var texture := material.get_shader_parameter("albedo_texture") as Texture2D
	var effect := LibraCpuRibbonPrivateOffscreen.new()
	var camera := Camera3D.new()
	root.add_child(effect)
	root.add_child(camera)
	camera.position = Vector3(0, 0, 5)
	camera.current = true
	if effect.start_private(bytes, project, resource, material_path, material, texture, false):
		push_error("Unapproved material was accepted.")
		quit(1)
		return
	var wrong := resource.duplicate()
	wrong[0] ^= 1
	if effect.start_private(bytes, project, wrong, material_path, material, texture, true):
		push_error("Wrong material resource identity was accepted.")
		quit(1)
		return
	if effect.start_private(bytes, project, resource, material_path, material, texture, true):
		push_error("Unproven real-material lifetime was accepted.")
		quit(1)
		return
	if effect.advance_private(0.0, 0.0, camera) or not effect.pixels_private().is_empty():
		push_error("Rejected private material exposed a frame.")
		quit(1)
		return
	effect.queue_free()
	camera.queue_free()
	quit(0)
