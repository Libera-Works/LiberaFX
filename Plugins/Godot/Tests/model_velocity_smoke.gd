extends SceneTree

# #573 (docs/design/model-velocity.md): Godot cannot be told where a particle was in the frame before, so its models have no
# velocity; but they must never have a false one. Read from the engine's own velocity texture, which a CompositorEffect asks for, as
# temporal anti-aliasing does. A cube of Godot moves in the left half: it has its velocity in each frame, so the reading works.
# - Models that the CPU writes, and those the GPU writes: none, over births and deaths, and while the owner moves.
# - A card whose models change from the CPU to the GPU shows what one shows that was on the GPU from the start.
# - The models of a small GPU effect are drawn at all.
const CUBE := "/Engine/BasicShapes/Cube.Cube"
const MATERIAL := "/Game/LiberaTests/M_Parameters"
const SIZE := 320
const WARM := 300 # one is born and one dies every second, after five seconds
const LOOK := 90
const COUNT := "#version 450
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0) uniform sampler2D velocity;
layout(set = 0, binding = 1, std430) buffer Result { uint moving[2]; };
void main()
{
	ivec2 size = textureSize(velocity, 0), place = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(place, size))) return;
	vec2 moved = texelFetch(velocity, place, 0).xy;
	if (moved.x > -0.9 && length(moved) > 0.0003) atomicAdd(moving[place.x * 2 < size.x ? 0 : 1], 1); // -1: none was written
}"


# How many pixels of each half of the picture have a velocity.
class Velocity extends CompositorEffect:
	var device := RenderingServer.get_rendering_device()
	var shader: RID
	var pipeline: RID
	var sampler: RID
	var result: RID
	var frames := 0

	func _init() -> void:
		effect_callback_type = CompositorEffect.EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
		needs_motion_vectors = true
		var source := RDShaderSource.new()
		source.source_compute = COUNT
		shader = device.shader_create_from_spirv(device.shader_compile_spirv_from_source(source))
		pipeline = device.compute_pipeline_create(shader)
		sampler = device.sampler_create(RDSamplerState.new())
		result = device.storage_buffer_create(8)

	func _render_callback(_type: int, data: RenderData) -> void:
		var buffers: RenderSceneBuffersRD = data.get_render_scene_buffers()
		var size := buffers.get_internal_size()
		var texture := RDUniform.new()
		texture.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
		texture.binding = 0
		texture.add_id(sampler)
		texture.add_id(buffers.get_velocity_texture())
		var counts := RDUniform.new()
		counts.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		counts.binding = 1
		counts.add_id(result)
		device.buffer_clear(result, 0, 8)
		var list := device.compute_list_begin()
		device.compute_list_bind_compute_pipeline(list, pipeline)
		device.compute_list_bind_uniform_set(list, UniformSetCacheRD.get_cache(shader, 0, [texture, counts]), 0)
		device.compute_list_dispatch(list, (size.x + 7) / 8, (size.y + 7) / 8, 1)
		device.compute_list_end()
		frames += 1

	func moving() -> PackedInt32Array:
		return device.buffer_get_data(result).to_int32_array()

	func close() -> void:
		for rid in [pipeline, shader, sampler, result]:
			device.free_rid(rid)


var failures := 0
var velocity: Velocity
var ruler := MeshInstance3D.new()
var step := 0


func _initialize() -> void:
	run.call_deferred()


func check(condition: bool, message: String) -> bool:
	if not condition:
		push_error("FAIL: " + message)
		failures += 1
	return condition


func hook(name: String, enabled: bool) -> void:
	var probe: Variant = ClassDB.instantiate("LiberaFxEffect")
	probe.call(name, enabled)
	probe.free()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	root.size = Vector2i(SIZE, SIZE)
	velocity = Velocity.new()
	var compositor := Compositor.new()
	compositor.compositor_effects = [velocity]
	var camera := Camera3D.new()
	camera.compositor = compositor
	root.add_child(camera)
	camera.look_at_from_position(Vector3(0, 2, 9), Vector3(0, 2, 0))
	camera.make_current()
	ruler.mesh = BoxMesh.new()
	root.add_child(ruler)
	for surface in ["opaque", "masked"]:
		await no_false_velocity("surface-cpu-model-" + surface, false)
		await no_false_velocity("surface-cpu-model-" + surface, true)
		await no_false_velocity("surface-gpu-model-" + surface, true)
	await changes_to_the_gpu("surface-cpu-model-opaque")
	camera.compositor = null
	velocity.close()
	if failures == 0:
		print("PASS: the models never have a false velocity, and a card that changes to the GPU shows its models")
	quit(1 if failures else 0)


func start(package: String) -> Variant:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	player.position = Vector3(2.5, 0, 0)
	player.set_mesh_binding(CUBE, BoxMesh.new())
	var material := StandardMaterial3D.new()
	material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	player.set_material_binding(MATERIAL, material)
	check(player._play_package(FileAccess.get_file_as_bytes("res://%s.lfxp" % package)) == 0, package + " plays")
	player.set_process_internal(false)
	return player


# One frame: the effect and the cube of Godot, which goes up and down with 1 m/s.
func frame(player: Variant) -> void:
	step += 1
	ruler.position = Vector3(-3, 1.5 + absf(fmod(step / 60.0, 2.0) - 1.0), 0)
	check(player._advance(1.0 / 60.0) == 0, "a frame")
	await RenderingServer.frame_post_draw


# How many pixels of the right half show a model.
func seen(image: Image) -> int:
	var count := 0
	for y in range(0, image.get_height(), 2):
		for x in range(image.get_width() / 2, image.get_width(), 2):
			if not image.get_pixel(x, y).is_equal_approx(image.get_pixel(image.get_width() - 1, 0)):
				count += 1
	return count


func no_false_velocity(package: String, on_gpu: bool) -> void:
	var what := "%s, %s" % [package, "written by the GPU" if on_gpu else "written by the CPU"]
	hook("_test_set_cpu_sprites_on_gpu", on_gpu)
	var player: Variant = start(package)
	for index in WARM:
		await frame(player)
	var drawn := seen(root.get_texture().get_image())
	check(drawn > 50, "%s: the models are seen, %d pixels" % [what, drawn])
	for moves in [false, true]:
		var bad := 0
		var worst := 0
		var ruled := 0
		for index in LOOK:
			if moves:
				player.position.x = 2.5 + 0.3 * sin(index * 0.2)
			await frame(player)
			var moving := velocity.moving()
			ruled += 1 if moving[0] > 20 else 0
			bad += 1 if moving[1] > 0 else 0
			worst = maxi(worst, moving[1])
		print("OBS %s, the owner %s: %d frames with a velocity, at most %d pixels" % [what, "moves" if moves else "stands", bad, worst])
		check(ruled >= LOOK - 4, "%s: the cube of Godot has its velocity, in %d of %d frames" % [what, ruled, LOOK])
		check(bad == 0, "%s, the owner %s: a false velocity in %d of %d frames, at most %d pixels" %
				[what, "moves" if moves else "stands", bad, LOOK, worst])
	player.free()
	hook("_test_set_cpu_sprites_on_gpu", true)
	await process_frame


func changes_to_the_gpu(package: String) -> void:
	var pictures: Array[Image] = []
	for change in [false, false, true]: # the first warms up: Godot compiles its pipelines meanwhile
		hook("_test_set_cpu_sprites_on_gpu", not change)
		var player: Variant = start(package)
		for index in WARM + 61: # an odd number of frames on the CPU: the half that is drawn changes with each
			await frame(player)
		hook("_test_set_cpu_sprites_on_gpu", true)
		for index in 30:
			await frame(player)
		pictures.append(root.get_texture().get_image())
		player.free()
		await process_frame
	var other := 0
	for y in range(0, SIZE, 2):
		for x in range(SIZE / 2, SIZE, 2):
			var left := pictures[1].get_pixel(x, y)
			var right := pictures[2].get_pixel(x, y)
			if absf(left.r - right.r) + absf(left.g - right.g) + absf(left.b - right.b) > 0.1:
				other += 1
	print("OBS %s, from the CPU to the GPU: %d other pixels of %d" % [package, other, seen(pictures[1])])
	check(seen(pictures[1]) > 50 and other < 8, "%s: a card that changed to the GPU shows its models, %d other pixels" % [package, other])
