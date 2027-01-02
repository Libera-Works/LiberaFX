extends SceneTree

# #302 a project's own renderer that nobody registered (project-renderer.lfxp, Tests/ProjectRendererFixture.cs), as Unity's
# LiberaProjectRendererVerification and Unreal's Libera.Runtime.ProjectRendererMissing: the effect plays, its decal "Floor" is
# drawn, the two draws of the project's renderer are not. They are counted when their scope starts (the root and one instance of
# the group "Cell"), the statistics name the renderer, and one warning says it, once per name and run.
# project-renderer.decal.lfxp is the same effect with decals in place of those draws: there every place is drawn.
# Seen straight from above on a black ground under white ambient light. Effect +z is Godot's -Z. The Draw Matrix of "Cell"
# (scale 2, x + 1) applies to the particles' places in the effect, so the group at z = 4 is drawn at z = 8, 2 m a square.
# Then the test registers the renderer, while an effect plays and before: what its code is told, in which order, that what it puts
# under its parent is seen in the right places, and that it may unregister itself and stop its effect.
# Fixtures: LiberaFx.Tests --visual-check-fixtures.
const RENDERER := "tests.renderers.fx/Rings"
const TYPE_ID := "30200000-0000-4000-8000-000000000001"
# Compiled after the extension is loaded: its base class is not there before. A box for each particle.
const RINGS := """
extends LiberaRenderer
static var all := []
static var drawing := Callable()
var calls := ""
var setup
var items := []
var places := PackedVector3Array()
var kept
func _begin(given):
	all.append(self)
	calls += "b"
	setup = given
	for index in 5:
		var item := MeshInstance3D.new()
		item.mesh = BoxMesh.new()
		item.mesh.size = Vector3.ONE * 0.8
		item.material_override = StandardMaterial3D.new()
		item.material_override.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		setup.get_parent().add_child(item)
		items.append(item)
func _draw(frame):
	calls += "d"
	places = frame.get_column("position")
	for index in items.size():
		items[index].visible = index < places.size()
		if index < places.size(): items[index].position = places[index]
	kept = frame
	if drawing.is_valid(): drawing.call(self)
	calls += "."
func _end():
	calls += "e"
"""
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
	await registered()
	OS.remove_logger(log)
	if failures == 0:
		print("PASS: a project's renderer draws what it is given; one that nobody registered is left out, counted and named")
	quit(1 if failures > 0 else 0)


func registered() -> void:
	var rings: Variant = GDScript.new()
	rings.source_code = RINGS
	check(rings.reload() == OK, "the renderer's script compiles")
	var register := func(type_id: String) -> bool:
		return ClassDB.class_call_static("LiberaRenderers", "register", RENDERER, type_id, Callable(rings, "new"))
	check(register.call(TYPE_ID.left(-1) + "2"), "registered with another type id")
	var effect: Variant = play("project-renderer.lfxp")
	step(effect)
	check(rings.all.is_empty() and missing(effect)[1].size() == 1, "the type id is checked, too")
	register.call(TYPE_ID) # while the effect plays
	step(effect)
	check(rings.all.size() == 2 and missing(effect)[1].is_empty(), "one object for each draw of each instance: %d" % rings.all.size())
	step(effect)
	for one in rings.all:
		check(one.calls == "bd.d.", "begun once, drawn each frame: " + one.calls)
		var apart: float = 1.0 if one.places.size() == 5 else 2.0 # the Draw Matrix of "Cell"
		check(one.places.size() == (5 if apart == 1.0 else 3), "its particles: %s" % one.places)
		var row: Array = Array(one.places)
		row.sort() # Rings come from far to near, so not in the order of their row
		for index in range(1, row.size()):
			check(is_equal_approx(row[index].distance_to(row[index - 1]), apart), "%f m apart: %s" % [apart, one.places])
		var setup: Variant = one.setup
		check(setup.get_effect() == effect, "the setup names the effect")
		check(setup.get_value("rings", 0) == 3 and setup.get_value("filled", false) == true and setup.get_value("label", "") == "A" and
			setup.get_value("tint", null) == Color(1, 0.5, 0.25, 1) and setup.get_value("none", 7) == 7, "the card's own parameters")
	var seen := await look(effect, "project-renderer-registered")
	check(seen["rings"] and seen["floor"] and seen["cell"], "what the code makes stands where the particles are: %s" % seen)
	var early: Array = rings.all.duplicate()
	effect.scale = Vector3(2, 2, 2)
	register.call(TYPE_ID) # again, as a reload does
	step(effect)
	check(early.all(func(one: Variant) -> bool: return one.calls.ends_with(".e")) and rings.all.size() == 4, "a second registration replaces the running draws")
	check(rings.all[2].setup.get_parent().global_basis.is_equal_approx(Basis.IDENTITY), "the parent does not turn or scale with its owner")
	ClassDB.class_call_static("LiberaRenderers", "unregister", RENDERER)
	step(effect)
	check(rings.all.all(func(one: Variant) -> bool: return one.calls.count("e") == 1), "unregistered: every draw has ended")
	effect.free()

	var sample: Variant = load("res://rings.gd") # of the guide
	check(ClassDB.class_call_static("LiberaRenderers", "register", RENDERER, TYPE_ID, Callable(sample, "new")), "the guide's renderer is registered")
	effect = play("project-renderer.lfxp")
	step(effect)
	var shown: Array = effect.find_children("*", "MeshInstance3D", true, false).filter(
		func(item: MeshInstance3D) -> bool: return item.mesh is SphereMesh and item.visible)
	check(shown.size() == 8, "the sample of the guide shows a sphere for each of the 5 and 3 particles: %d" % shown.size())
	effect.free()
	var autoload: Node = load("res://register.gd").new()
	root.add_child(autoload)
	check(ClassDB.class_call_static("LiberaRenderers", "unregister", "studio.renderers.fx/Rings"), "the guide's autoload registers it")
	autoload.free()

	rings.all.clear()
	register.call(TYPE_ID)
	effect = play("project-renderer.lfxp")
	rings.drawing = func(one: Variant) -> void:
		ClassDB.class_call_static("LiberaRenderers", "unregister", RENDERER)
		effect.stop()
		check(one.kept.get_ids().size() == one.places.size() and not one.calls.contains("e"), "what the code uses lives until it returns")
	effect._advance(1.0 / 60.0)
	await process_frame
	check(rings.all.size() == 1 and rings.all[0].calls == "bd.e", "an effect that its renderer stops ends the object once, and begins no other: %s" %
		[rings.all.map(func(one: Variant) -> String: return one.calls)])
	rings.drawing = Callable()
	rings.all.clear()
	effect.free()


func step(effect: Variant) -> void:
	check(effect._advance(1.0 / 60.0) == 0, "the effect advances")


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
