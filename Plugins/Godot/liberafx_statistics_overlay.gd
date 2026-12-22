## LIBERA FX statistics overlay (#128, docs/site/limits-and-costs.md).
## Add this script to a CanvasLayer. It lists every playing LiberaFxEffect under `root_path` (the whole scene when empty)
## with its CPU time, particles, memory and the counters that are not zero (drops, truncations, skips), each with the
## limit that caused it. It reads get_statistics() twice a second; remove the layer for shipping builds.
extends CanvasLayer

@export var root_path: NodePath
@export_range(0.1, 5.0, 0.1) var interval_seconds := 0.5
@export var font_size := 14

var _label: Label
var _elapsed := 0.0


func _ready() -> void:
	layer = 128
	_label = Label.new()
	_label.position = Vector2(8, 8)
	_label.add_theme_font_size_override("font_size", font_size)
	_label.add_theme_color_override("font_shadow_color", Color(0, 0, 0, 0.8))
	add_child(_label)


func _process(delta: float) -> void:
	_elapsed += delta
	if _elapsed < interval_seconds:
		return
	_elapsed = 0.0
	var root := get_node_or_null(root_path) if not root_path.is_empty() else get_tree().current_scene
	if root == null:
		_label.text = ""
		return
	var lines: PackedStringArray = []
	for player in _players(root):
		var stats: Dictionary = player.get_statistics()
		if stats.is_empty():
			continue
		lines.append("%s  CPU %.3f ms (max %.3f)  particles %d/%d  %.1f KiB  GPU %d slots %.1f KiB" % [
			player.name, stats.cpu_ms_last, stats.cpu_ms_max, stats.cpu_particles, stats.cpu_capacity,
			stats.cpu_bytes / 1024.0, stats.gpu_capacity, stats.gpu_bytes / 1024.0])
		if int(stats.get("cameras_without_view_layer", 0)) > 0:
			lines.append("    %d camera(s) past libera_fx/lod/view_layer_count draw no camera-dependent cards" %
				int(stats.cameras_without_view_layer))
		if int(stats.get("lod_models_drawing_capacity", 0)) > 0:
			lines.append("    %d GPU model draw(s) run every particle slot: the mesh has LODs (Import dock: Generate LODs)" %
				int(stats.lod_models_drawing_capacity))
		for pack in stats.get("node_packs", []):
			if pack.changed:
				lines.append("    node pack %s: exported with %s, the shaders have %s (changed since the export)" % [pack.id, pack.exported_version, pack.version])
		var counters: Dictionary = stats.counters
		for id in counters:
			var counter: Dictionary = counters[id]
			if int(counter.value) == 0:
				continue
			var cite := "" if String(counter.limit).is_empty() else "  [limit %s: %s]" % [counter.limit, counter.limit_class]
			lines.append("    %s %d%s" % [id, counter.value, cite])
	_label.text = "\n".join(lines)


func _players(node: Node) -> Array:
	var found := []
	if node.has_method("get_statistics") and node.is_class("LiberaFxEffect") and node.call("is_playing"):
		found.append(node)
	for child in node.get_children():
		found.append_array(_players(child))
	return found
