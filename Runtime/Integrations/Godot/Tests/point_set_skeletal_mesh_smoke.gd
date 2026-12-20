extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# Skeletal Mesh Point Sets (#103 phase 5), as Unreal's Libera.Runtime.PointSetSkeletalMesh: the GPU Point Set fixture
# on the Skeletal Mesh "res://skeletal_test.tres", bound to a 1 m box skinned to the single bone of a Skeleton3D.
# The bone is raised 2 m before play; the player supplies the reference pose, the skin and the pose before every
# advance, and every GPU particle spawns on the raised box. A blend shape "Lift" (+1 m, at full value) moves the
# points before skinning, so the box ends up 3 m up. Copy gpu-skeletal-mesh-godot.lfxp next to this script.
# #210 bone groups, as Unity's LiberaPointSetSkeletalMeshVerification: gpu-skeletal-bones-godot.lfxp is the same effect
# weighted by the bone "Hand_L" (a mask at 0.5) on a second box whose +x half is skinned to "Hand_L" and the rest to
# "Root" (both at rest): no particle comes from the -x face, some from the +x face.
# Needs a real RenderingDevice (not headless).

const IDENTITY = "res://skeletal_test.tres"


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes("res://gpu-skeletal-mesh-godot.lfxp")
	if not check(not bytes.is_empty(), "Fixture exists"):
		return
	bytes[28] = 0 # Root GPU particles need a manually ended root, as on Unreal.
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 1, 10)
	camera.make_current()
	var holder := Node3D.new()
	root.add_child(holder)
	var skeleton := Skeleton3D.new()
	skeleton.add_bone("root")
	holder.add_child(skeleton)
	var arrays := BoxMesh.new().get_mesh_arrays()
	var count: int = (arrays[Mesh.ARRAY_VERTEX] as PackedVector3Array).size()
	var bones := PackedInt32Array()
	var weights := PackedFloat32Array()
	for i in count:
		bones.append_array([0, 0, 0, 0])
		weights.append_array([1.0, 0.0, 0.0, 0.0])
	arrays[Mesh.ARRAY_BONES] = bones
	arrays[Mesh.ARRAY_WEIGHTS] = weights
	var mesh := ArrayMesh.new()
	mesh.add_blend_shape("Lift")
	var lift := []
	lift.resize(Mesh.ARRAY_MAX)
	var lifted := (arrays[Mesh.ARRAY_VERTEX] as PackedVector3Array).duplicate()
	for i in count:
		lifted[i] += Vector3(0, 1, 0)
	lift[Mesh.ARRAY_VERTEX] = lifted
	lift[Mesh.ARRAY_NORMAL] = arrays[Mesh.ARRAY_NORMAL]
	lift[Mesh.ARRAY_TANGENT] = arrays[Mesh.ARRAY_TANGENT]
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays, [lift])
	var skin := Skin.new()
	skin.add_bind(0, Transform3D.IDENTITY)
	var instance := MeshInstance3D.new()
	instance.mesh = mesh
	instance.skin = skin
	skeleton.add_child(instance)
	instance.skeleton = instance.get_path_to(skeleton)
	skeleton.set_bone_pose_position(0, Vector3(0, 2, 0))
	instance.set_blend_shape_value(0, 1.0)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.set_mesh_binding(IDENTITY, mesh) == 0, "Bind the skeletal mesh"):
		return
	if not check(player.play_package(bytes) == 0, "Play: " + player.get_gpu_error()):
		return
	# 500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 30:
		await process_frame
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "GPU particle readback: " + str(read.get("error", ""))):
		return
	var state: PackedFloat32Array = read["state"]
	var state_bytes := state.to_byte_array()
	var alive := 0
	var raised := 0
	for index in int(read["capacity"]):
		if not GpuParticles.alive(state_bytes, index):
			continue
		alive += 1
		var p := GpuParticles.position(state_bytes, index)
		if absf(p.x) <= 0.501 and absf(p.z) <= 0.501 and p.y >= 2.499 and p.y <= 3.501:
			raised += 1
		if alive == 1:
			print("OBS: particle ", p)
	print("OBS: alive ", alive, ", on the raised box ", raised)
	if not check(alive == 64 and raised == 64, "Every GPU particle spawns on the posed (raised) and morphed (lifted) box"):
		return
	player.stop()
	if not await bone_groups():
		return
	print("PASS: Godot Skeletal Mesh Point Sets match Unreal")
	quit(0)


# #210: Point Set Weight by the bone group "Hand_L" on a two-bone box.
func bone_groups() -> bool:
	var bytes := FileAccess.get_file_as_bytes("res://gpu-skeletal-bones-godot.lfxp")
	if not check(not bytes.is_empty(), "Bone group fixture exists"):
		return false
	bytes[28] = 0
	var holder := Node3D.new()
	root.add_child(holder)
	var skeleton := Skeleton3D.new()
	skeleton.add_bone("Root")
	skeleton.add_bone("Hand_L")
	holder.add_child(skeleton)
	var arrays := BoxMesh.new().get_mesh_arrays()
	var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var bones := PackedInt32Array()
	var weights := PackedFloat32Array()
	for vertex in vertices:
		bones.append_array([1 if vertex.x > 0.0 else 0, 0, 0, 0])
		weights.append_array([1.0, 0.0, 0.0, 0.0])
	arrays[Mesh.ARRAY_BONES] = bones
	arrays[Mesh.ARRAY_WEIGHTS] = weights
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var skin := Skin.new()
	skin.add_bind(0, Transform3D.IDENTITY)
	skin.add_bind(1, Transform3D.IDENTITY)
	var instance := MeshInstance3D.new()
	instance.mesh = mesh
	instance.skin = skin
	skeleton.add_child(instance)
	instance.skeleton = instance.get_path_to(skeleton)
	var player: Variant = ClassDB.instantiate("LiberaEffectPlayer")
	holder.add_child(player)
	if not check(player.set_mesh_binding(IDENTITY, mesh) == 0, "Bind the two-bone mesh"):
		return false
	if not check(player.play_package(bytes) == 0, "Play bone groups: " + player.get_gpu_error()):
		return false
	# 500 ms of 1/60 s frames (the runner's --fixed-fps 60).
	for _frame in 30:
		await process_frame
	var read: Dictionary = player.call("_test_read_gpu_particles", 0)
	if not check(read.get("result", -1) == 0, "Bone group GPU readback: " + str(read.get("error", ""))):
		return false
	var state: PackedFloat32Array = read["state"]
	var state_bytes := state.to_byte_array()
	var alive := 0
	var left_face := 0
	var right_face := 0
	for index in int(read["capacity"]):
		if not GpuParticles.alive(state_bytes, index):
			continue
		alive += 1
		var x := GpuParticles.position(state_bytes, index).x
		if absf(x + 0.5) < 1e-3:
			left_face += 1
		if absf(x - 0.5) < 1e-3:
			right_face += 1
	print("OBS: bone group alive ", alive, ", -x face ", left_face, ", +x face ", right_face)
	if not check(alive == 64 and left_face == 0 and right_face > 0, "The bone group Hand_L never emits from the Root face"):
		return false
	player.stop()
	return true


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
