extends SceneTree

# #302 a project's own renderer that nobody registered (project-renderer.lfxp, Tests/ProjectRendererFixture.cs), as Unity's
# LiberaProjectRendererVerification and Unreal's Libera.Runtime.ProjectRendererMissing: the effect plays, its decal "Floor" is
# drawn, the two draws of the project's renderer are not. They are counted when their scope starts (the root and one instance of
# the group "Cell"), the statistics name the renderer, and one warning says it, once per name and run.
# project-renderer.decal.lfxp is the same effect with decals in place of those draws: there every place is drawn.
# Seen straight from above on a black ground under white ambient light. Effect +z is Godot's -Z. The Draw Matrix of "Cell"
# (scale 2, x + 1) applies to the particles' places in the effect, so the group at z = 4 is drawn at z = 8, 2 m a square.
# Fixtures: LiberaFx.Tests --visual-check-fixtures.
const RENDERER := "tests.renderers.fx/Rings"
const SIZE := 512
const METRES := 20.0
const PLACES := {"rings": Vector3(-1, 0, 0), "floor": Vector3(-1, 0, 3), "cell": Vector3(-1, 0, -8)}
var failures := 0
var viewport: SubViewport
var camera: Camera3D


class WarningLog:
	extends Logger
	var lock := Mutex.new()
	var warnings: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		var text := code + " " + rationale
		if text.contains("is registered"):
			lock.lock()
			warnings.append(text)
			lock.unlock()


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		GDExtensionManager.load_extension(EXTENSION)
	var log := WarningLog.new()
	OS.add_logger(log)
	scene()

	var decals: Variant = play("project-renderer.decal.lfxp")
	var seen := await look(decals, "project-renderer-decal")
	check(seen["rings"] and seen["floor"] and seen["cell"], "as decals all three places are drawn: %s" % seen)
	check(missing(decals) == [0, PackedStringArray()] and log.warnings.is_empty(), "nothing is missing there: %s" % [missing(decals)])
	decals.free()

	var effect: Variant = play("project-renderer.lfxp")
	seen = await look(effect, "project-renderer")
	check(seen["floor"] and not seen["rings"] and not seen["cell"], "only the decal is drawn: %s" % seen)
	check(missing(effect) == [2, PackedStringArray([RENDERER])], "the root's draw and the instance's are counted, their renderer is named once: %s" % [missing(effect)])
	effect.free()

	effect = play("project-renderer.lfxp")
	await look(effect, "project-renderer-again")
	check(missing(effect)[0] == 2, "a second play counts anew: %s" % [missing(effect)])
	check(log.warnings.size() == 1 and log.warnings[0].contains("no renderer '%s' is registered, so its draw is left out." % RENDERER),
		"one warning in the run: %s" % [log.warnings])
	effect.free()
	OS.remove_logger(log)
	if failures == 0:
		print("PASS: a project's renderer that nobody registered is left out, counted and named")
	quit(1 if failures > 0 else 0)


func scene() -> void:
	viewport = SubViewport.new()
	viewport.size = Vector2i(SIZE, SIZE)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	viewport.own_world_3d = true
	root.add_child(viewport)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color.WHITE
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	camera = Camera3D.new()
	camera.environment = plain
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = METRES
	viewport.add_child(camera)
	camera.look_at_from_position(Vector3(0, 10, 0), Vector3.ZERO, Vector3.FORWARD)
	camera.make_current()
	# In strips: the Mobile renderer draws at most 8 decals on one mesh.
	var strip := PlaneMesh.new()
	strip.size = Vector2(1, 30)
	var black := StandardMaterial3D.new()
	black.albedo_color = Color.BLACK
	black.metallic_specular = 0.0
	black.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
	strip.material = black
	for index in 30:
		var ground := MeshInstance3D.new()
		ground.mesh = strip
		ground.position.x = index - 14.5
		viewport.add_child(ground)


func play(file: String) -> Variant:
	var effect: Variant = ClassDB.instantiate("LiberaFxEffect")
	viewport.add_child(effect)
	effect.set_process_internal(false)
	check(effect._play_package(FileAccess.get_file_as_bytes("res://" + file)) == 0, "%s plays: %s" % [file, effect.get_gpu_error()])
	return effect


# Which places are not black.
func look(effect: Variant, label: String) -> Dictionary:
	for frame in 6:
		check(effect._advance(1.0 / 60.0) == 0, "%s: frame %d advances" % [label, frame])
		await process_frame
	await RenderingServer.frame_post_draw
	var image: Image = load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), label)
	var result := {}
	for place in PLACES:
		var at := camera.unproject_position(PLACES[place])
		var color := image.get_pixel(int(at.x), int(at.y))
		result[place] = maxf(color.r, maxf(color.g, color.b)) > 0.1
	return result


func missing(effect: Variant) -> Array:
	var statistics: Dictionary = effect.get_statistics()
	return [int(statistics.counters.rendererMissing.value), statistics.missing_renderers]


func check(condition: bool, label: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)
