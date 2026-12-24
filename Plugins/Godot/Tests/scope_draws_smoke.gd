extends SceneTree

# #369 scope-draws.lfxp (--effect-node-fixtures, Tests/ScopeDrawsFixture.cs): every renderer inside a Spawnable Group, as
# Unity's LiberaScopeDrawsVerification and Unreal's Libera.Runtime.ScopeDraws. The game's Signal "place" spawns two instances
# at once, 3 m left and right of the owner. Seen straight from above, over a black ground that receives the decals, an instance is
# two columns (CPU at x = -1, GPU at x = +1; the GPU ones in a group of their own) of 2 m cells: sprite, model, ribbon, decal,
# metaball and an Effect node. Checks: every cell of both instances is drawn; Stop with both running leaves nothing; a
# second play gives the same picture.

const ROWS := ["sprite", "model", "ribbon", "decal", "metaball", "effect node"]
const SIZE := 640
const METRES := 13.0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION := "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK, "Extension library loaded"):
			return
	var bytes := FileAccess.get_file_as_bytes(OS.get_environment("LIBERAFX_SCOPE_DRAWS_FIXTURE"))
	if not check(not bytes.is_empty(), "scope-draws.lfxp exists"):
		return
	var viewport := SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.own_world_3d = true
	viewport.world_3d = World3D.new()
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := scene(viewport)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(player)
	var first := await play(player, bytes, viewport)
	if first == null:
		return
	var covered := cells(first, camera)
	print("OBS: scope draws, drawn part of each cell: ", covered)
	for cell in covered:
		if not check(covered[cell] > 0.04, "%s is drawn (%.3f of its cell)" % [cell, covered[cell]]):
			return
	for place in ["left", "right"]: # #378: ribbons of the same Size are equally wide; the GPU one was twice as wide
		var gpu: float = covered[place + " GPU ribbon"]
		var cpu: float = covered[place + " CPU ribbon"]
		if not check(absf(gpu - cpu) < 0.03, "The %s GPU ribbon is as wide as the CPU ribbon (%.3f, %.3f)" % [place, gpu, cpu]):
			return
	player.stop() # with both instances running
	var empty := cells(await picture(viewport, "stopped"), camera)
	for cell in empty:
		if not check(empty[cell] == 0.0, "Nothing of %s is left after Stop (%.3f)" % [cell, empty[cell]]):
			return
	var second := await play(player, bytes, viewport)
	if second == null:
		return
	var again := cells(second, camera)
	for cell in covered:
		if not check(absf(again[cell] - covered[cell]) < 0.02, "%s looks the same when it is played again (%.3f, %.3f)" % [
				cell, covered[cell], again[cell]]):
			return
	player.stop()
	viewport.queue_free()
	await process_frame
	print("PASS: Godot draws every renderer inside a Spawnable Group, two instances at once")
	quit(0)


# The empty black world of the visual checks (visual_decal_soft_smoke.gd), seen from above: screen right = +X, up = -Z.
func scene(viewport: SubViewport) -> Camera3D:
	var ground := MeshInstance3D.new()
	var plane := PlaneMesh.new()
	plane.size = Vector2(30, 30)
	ground.mesh = plane
	var black := StandardMaterial3D.new()
	black.albedo_color = Color.BLACK
	black.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	black.metallic_specular = 0.0
	ground.material_override = black
	viewport.add_child(ground)
	var light := DirectionalLight3D.new()
	light.rotation_degrees = Vector3(-90, 0, 0)
	viewport.add_child(light)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color.BLACK
	plain.ambient_light_energy = 0.0
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	plain.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var camera := Camera3D.new()
	camera.environment = plain
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = METRES
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3(0, 0, -1))
	camera.make_current()
	return camera


func play(player: Variant, bytes: PackedByteArray, viewport: SubViewport) -> Image:
	if not check(player._play_package(bytes) == 0, "scope-draws.lfxp plays: " + str(player.get_gpu_error())):
		return null
	player.set_process_internal(false)
	if not check(player._advance(0.0) == 0, "The effect starts"):
		return null
	for x in [-3.0, 3.0]:
		if not check(player.send_signal("place", Vector3(x, 0, 0)) == 0, "The Signal spawns an instance at %.0f m" % x):
			return null
	# GPU decals come from rows that are read back a few frames later.
	for frame in range(30):
		if not check(player._advance(1.0 / 60.0) == 0, "Frame %d advances" % frame):
			return null
		await process_frame
	return await picture(viewport, "scope-draws")


func picture(viewport: SubViewport, label: String) -> Image:
	await process_frame
	await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), label)


# The part of each cell's middle 1.6 m that is not black. The effect's forward is Godot's -Z.
func cells(image: Image, camera: Camera3D) -> Dictionary:
	var result := {}
	var half := int(0.8 * SIZE / METRES)
	for place in [["left", -3.0], ["right", 3.0]]:
		for side in [["CPU", -1.0], ["GPU", 1.0]]:
			for row in range(ROWS.size()):
				var at := camera.unproject_position(Vector3(place[1] + side[1], 0, -(5.0 - 2.0 * row)))
				var lit := 0
				for y in range(int(at.y) - half, int(at.y) + half):
					for x in range(int(at.x) - half, int(at.x) + half):
						var color := image.get_pixel(clampi(x, 0, SIZE - 1), clampi(y, 0, SIZE - 1))
						if maxf(color.r, maxf(color.g, color.b)) > 0.1:
							lit += 1
				result["%s %s %s" % [place[0], side[0], ROWS[row]]] = lit / float(4 * half * half)
	return result


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
