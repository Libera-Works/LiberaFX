@tool
extends EditorScenePostImport
## The import script of Humanoid.glb (its Import settings name it). It gives the clips of the figure the tracks that play the effects,
## as one would add them in the Animation panel: a value track for "active" of the trail, and for each foot a value track for the place
## of its dust and a Call Method track for play().
##
## The times and places come from the file itself, so they always fit the movements: the extras of each clip hold the ranges in which
## the blade cuts (trail) and the moments when a foot comes down (landings). The nodes stand in effects_in_animations.tscn.

const TRAIL := "../Blade/Trail"
const DUST := {"l": "../DustLeft", "r": "../DustRight"}


func _post_import(scene: Node) -> Object:
	var player := scene.find_child("AnimationPlayer") as AnimationPlayer
	for clip: Dictionary in clips(get_source_file()):
		var animation := player.get_animation(clip["name"])
		if clip["name"] in ["Idle", "Walk"]:
			animation.loop_mode = Animation.LOOP_LINEAR
		var events: Dictionary = clip.get("extras", {})
		if events.has("trail"):
			add_trail(animation, events["trail"])
		for foot: String in DUST:
			add_dust(animation, DUST[foot], events.get("landings", []).filter(func(landing: Dictionary) -> bool: return landing["foot"] == foot))
	return scene


## "active": true plays the trail from its start, false finishes it. The track must be discrete.
func add_trail(animation: Animation, ranges: Array) -> void:
	var track := animation.add_track(Animation.TYPE_VALUE)
	animation.track_set_path(track, TRAIL + ":active")
	animation.value_track_set_update_mode(track, Animation.UPDATE_DISCRETE)
	animation.track_insert_key(track, 0.0, false)
	for cut: Dictionary in ranges:
		animation.track_insert_key(track, cut["from"], true)
		animation.track_insert_key(track, cut["to"], false)


func add_dust(animation: Animation, node: String, landings: Array) -> void:
	if landings.is_empty():
		return
	var place := animation.add_track(Animation.TYPE_VALUE)
	animation.track_set_path(place, node + ":transform")
	animation.value_track_set_update_mode(place, Animation.UPDATE_DISCRETE)
	var call := animation.add_track(Animation.TYPE_METHOD)
	animation.track_set_path(call, node)
	for landing: Dictionary in landings:
		var at: Array = landing["place"]
		animation.track_insert_key(place, landing["time"], Transform3D(Basis.from_scale(Vector3.ONE * landing["size"]), Vector3(at[0], at[1], at[2])))
		animation.track_insert_key(call, landing["time"], {"method": &"play", "args": []})


## The clips in the text of a .glb: after a head of 12 bytes comes the length of the text, a word, and the text.
static func clips(path: String) -> Array:
	var file := FileAccess.open(path, FileAccess.READ)
	file.seek(12)
	var length := file.get_32()
	file.get_32()
	return JSON.parse_string(file.get_buffer(length).get_string_from_utf8())["animations"]
