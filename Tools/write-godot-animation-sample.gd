extends SceneTree
## Writes the scene of Godot's sample for effects in animations (#287) into a project that has the add-on with Humanoid.glb and the two
## effects imported. Tools/Write-AnimationSamples.py makes that project, runs this in it and copies the result back.
## What happens when, and where the camera stands, comes from the extras of Humanoid.glb (Tools/HumanoidModel/events.py).

const FOLDER := "res://addons/liberafx/samples/animations/"
const SCENE := FOLDER + "effects_in_animations.tscn"
const PLAYER := "Figure/Humanoid/AnimationPlayer"


func _initialize() -> void:
	var extras := scene_extras(FOLDER + "Humanoid.glb")
	var show: Dictionary = extras["show"]
	var sample := Node3D.new()
	sample.name = "EffectsInAnimations"
	var figure := add(Node3D.new(), "Figure", sample, sample)
	var humanoid: Node = load(FOLDER + "Humanoid.glb").instantiate()
	add(humanoid, "Humanoid", figure, sample)
	var skeleton := humanoid.find_child("Skeleton3D") as Skeleton3D

	# The blade: a bone with the effect half its length (0.45 m) below the tip. The front of an effect is Godot's -Z, and there lies the tip.
	var blade := add(BoneAttachment3D.new(), "Blade", figure, sample) as BoneAttachment3D
	blade.set_use_external_skeleton(true)
	blade.set_external_skeleton(NodePath("../" + str(figure.get_path_to(skeleton))))
	blade.bone_name = extras["blade"]["bone"]
	var tip := skeleton.get_bone_rest(skeleton.find_bone(extras["blade"]["tip"])).origin
	var along := tip.normalized()
	var trail := effect("Trail", "SwordTrail.lfxp", blade, sample)
	trail.transform = Transform3D(Basis(Quaternion(Vector3.FORWARD, along)), tip - along * 0.45)
	trail.set("clip_player", NodePath("../../Humanoid/AnimationPlayer"))
	effect("DustLeft", "FootstepDust.lfxp", figure, sample)
	effect("DustRight", "FootstepDust.lfxp", figure, sample)

	var player := add(AnimationPlayer.new(), "Show", sample, sample) as AnimationPlayer
	var library := AnimationLibrary.new()
	library.add_animation("show", show_animation(show))
	player.add_animation_library("", library)
	player.autoplay = "show"
	surroundings(sample, show["camera"])

	var packed := PackedScene.new()
	var error := packed.pack(sample)
	if error == OK:
		error = ResourceSaver.save(packed, SCENE)
	sample.free()
	print("WRITTEN" if error == OK else "FAIL: %s" % error_string(error))
	quit(0 if error == OK else 1)


func add(node: Node, name: String, parent: Node, owner: Node) -> Node:
	node.name = name
	parent.add_child(node)
	node.owner = owner
	return node


func effect(name: String, package: String, parent: Node, owner: Node) -> Node3D:
	var node := add(ClassDB.instantiate("LiberaFxEffect"), name, parent, owner) as Node3D
	node.set("package", load(FOLDER + package))
	node.set("autoplay", false)
	return node


## The figure's way, and which clip begins when. A clip goes over into the next as long as the two overlap.
func show_animation(show: Dictionary) -> Animation:
	var animation := Animation.new()
	animation.length = show["length"]
	animation.loop_mode = Animation.LOOP_LINEAR
	var way := animation.add_track(Animation.TYPE_VALUE)
	animation.track_set_path(way, "Figure:position")
	for key: Dictionary in show["way"]:
		animation.track_insert_key(way, key["time"], Vector3(0, 0, key["z"]))
	var clips := animation.add_track(Animation.TYPE_METHOD)
	animation.track_set_path(clips, PLAYER)
	var before := 0.0
	for clip: Dictionary in show["clips"]:
		animation.track_insert_key(clips, clip["from"], {"method": &"play", "args": [StringName(clip["clip"]), maxf(before - clip["from"], 0.0)]})
		before = clip["to"]
	return animation


func surroundings(sample: Node3D, view: Dictionary) -> void:
	var ground := add(MeshInstance3D.new(), "Ground", sample, sample) as MeshInstance3D
	var plane := PlaneMesh.new()
	plane.size = Vector2(400, 400) # its end stays out of the picture
	var dark := StandardMaterial3D.new()
	dark.albedo_color = Color(0.02, 0.017, 0.014).linear_to_srgb() # dark, so that the dust shows
	dark.roughness = 1.0
	dark.metallic_specular = 0.0
	plane.material = dark
	ground.mesh = plane
	var camera := add(Camera3D.new(), "Camera", sample, sample) as Camera3D
	camera.fov = view["fov"]
	camera.look_at_from_position(vector(view["eye"]), vector(view["at"]))
	light(sample, "Sun", Vector3(-1.0, -1.6, -0.7), 1.6, true)
	light(sample, "Fill", Vector3(-0.3, -0.5, 1.0), 0.45, false) # the side that the first one leaves black
	var world := add(WorldEnvironment.new(), "World", sample, sample) as WorldEnvironment
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = Color(0.012, 0.014, 0.018).linear_to_srgb()
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.5, 0.55, 0.65)
	environment.ambient_light_energy = 0.25
	world.environment = environment


func light(sample: Node3D, name: String, along: Vector3, energy: float, shadow: bool) -> void:
	var lamp := add(DirectionalLight3D.new(), name, sample, sample) as DirectionalLight3D
	lamp.look_at_from_position(Vector3(0, 4, 0), Vector3(0, 4, 0) + along)
	lamp.light_energy = energy
	lamp.shadow_enabled = shadow


func vector(values: Array) -> Vector3:
	return Vector3(values[0], values[1], values[2])


func scene_extras(path: String) -> Dictionary:
	var file := FileAccess.open(path, FileAccess.READ)
	file.seek(12)
	var length := file.get_32()
	file.get_32()
	return JSON.parse_string(file.get_buffer(length).get_string_from_utf8())["scenes"][0]["extras"]
