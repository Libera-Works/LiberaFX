extends SceneTree

# #146 Quality Branch in Godot (docs/design/quality-lod.md §4.3): AuthoredQuality*.lfxp of CommentImageSmokeTests
# --authored-quality (AuthoredQualityTests). OnStart sends a Signal through a Quality Branch (High and up); its value
# (read_value) is 1 when it took whenTrue, 0 for whenFalse.
#   - the tier the game provides (LiberaFxEffect.quality_tier_override) decides: Low -> 0, Ultra -> 1;
#   - no tier provided -> the project's default tier baked into the package, else High: the plain package reads High
#     (1), the one compiled with Low as the project's default reads Low (0) until the game provides a tier.
var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
			push_error("FAIL: extension library not loaded")
			quit(1)
			return
	var ids: Variant = JSON.parse_string(FileAccess.get_file_as_string("res://AuthoredQuality.json"))
	if typeof(ids) != TYPE_DICTIONARY:
		push_error("FAIL: AuthoredQuality.json missing")
		quit(1)
		return
	var quality: String = ids["quality"]
	check(selected("res://AuthoredQuality.lfxp", -1, quality) == 1.0, "no tier provided reads High (whenTrue)")
	check(selected("res://AuthoredQuality.lfxp", 0, quality) == 0.0, "the game's Low takes whenFalse")
	check(selected("res://AuthoredQuality.lfxp", 3, quality) == 1.0, "the game's Ultra takes whenTrue")
	check(selected("res://AuthoredQualityDefaultLow.lfxp", -1, quality) == 0.0,
		"no tier provided reads the project's default tier (Low)")
	check(selected("res://AuthoredQualityDefaultLow.lfxp", 4, quality) == 1.0,
		"a tier the game provides wins over the project's default")
	# #391: the renderer it reports to Core, by its id in the engine definition.
	var ids_by_method := {"forward_plus": "forwardPlus", "mobile": "mobile", "gl_compatibility": "compatibility"}
	var method := RenderingServer.get_current_rendering_method()
	check(ClassDB.class_call_static(&"LiberaFxEffect", &"_renderer_id") == ids_by_method.get(method, method), "reports its renderer, " + method)
	if failures == 0:
		print("PASS: quality branch")
	quit(0 if failures == 0 else 1)


# The Quality Branch value after the first advance, or -1 when the package does not play.
func selected(path: String, tier: int, node: String) -> float:
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	player.quality_tier_override = tier
	var bytes := FileAccess.get_file_as_bytes(path)
	var value := -1.0
	if bytes.is_empty() or player._play_package(bytes) != 0 or not player.is_playing():
		push_error("FAIL: %s does not play" % path)
	else:
		player.set_process_internal(false)
		check(player._advance(1.0 / 60.0) == 0, "advance " + path)
		var values: PackedFloat64Array = player._read_value(node)
		if values.size() == 1:
			value = values[0]
		else:
			push_error("FAIL: no Quality Branch value in " + path)
	player.queue_free()
	return value


func check(condition: bool, message: String) -> void:
	if not condition:
		failures += 1
		push_error("FAIL: " + message)
