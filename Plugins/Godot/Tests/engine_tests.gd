extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")
const PackageScript := preload("res://liberafx_package.gd")

# #602 plays the scenes of the tests that are written once for every engine (docs/design/engine-tests.md) and writes down what it
# read. It judges nothing: Tools/Engine-Tests.py does. Arguments: <fixtures> <output>; the runner writes
# the scenes into <output>/scenes.json, the records go to <output>/godot.<renderer>/<scene>.json. Needs LIBERAFX_GODOT_TEST_HOOKS.

var players: Array = []
var holders: Array[Node3D] = []
var places: Array[Transform3D] = []
var sources := {}
var receivers := {}   # name -> [node, places it is asked about]
var camera: Camera3D
var eyes: Array[Camera3D] = []   # the cameras that the steps of a scene add: without a view they stand beside ours, in the root
var stage: Node   # what the scene plays in: the window, or a world of its own that is seen in pictures
var beside: SubViewport   # what the second camera sees
var folder: String
var bodies := {}   # name -> RigidBody3D
var probe: Variant   # asks the world about shared names
var heard: Array[String] = []
var signals: Array = []
var errors: Array = []   # what the signal failed said


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION) and GDExtensionManager.load_extension(EXTENSION) != GDExtensionManager.LOAD_STATUS_OK:
		push_error("The extension does not load")
		quit(1)
		return
	var arguments := OS.get_cmdline_user_args()
	var fixtures := arguments[0]
	var output := arguments[1].path_join("godot." + RenderingServer.get_current_rendering_method())
	DirAccess.make_dir_recursive_absolute(output)
	folder = output
	var scenes: Array = JSON.parse_string(FileAccess.get_file_as_string(arguments[1].path_join("scenes.json")))["scenes"]
	camera = Camera3D.new()
	root.add_child(camera)
	camera.position = Vector3(0, 0, 20)
	camera.make_current()
	for scene in scenes:
		if not scene.get("only", "") in ["", "godot"] or (RenderingServer.get_current_rendering_method() == "gl_compatibility" and not "godot.gl_compatibility" in scene.get("also", [])):
			continue
		await process_frame   # a scene starts before the nodes of a frame are processed, also after one that ended with a picture
		var record := {"error": "", "reads": {}, "frames": {}, "answers": {}}
		var warnings := Warnings.new()
		OS.add_logger(warnings)
		var wrong: Variant = await play(scene, fixtures, record)
		record["error"] = wrong if wrong is String else "the script of the player stopped in this scene; its error is in the log"
		OS.remove_logger(warnings)
		record["told"] = warnings.told
		record["errors"] = errors
		if players:
			players[0]._test_lose_fluid_readbacks(0)
			players[0]._test_clear_prepared_pools()   # the packages of a scene may stay
		Engine.physics_ticks_per_second = 60
		for node in holders + sources.values() + bodies.values() + receivers.values().map(func(item: Array) -> Node: return item[0]):
			node.queue_free()
		if players and scene["effects"].any(func(effect: Dictionary) -> bool: return effect["depth"]):
			players[0].call("_test_set_scene_depth", PackedFloat32Array(), 0, 0, PackedFloat64Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]), 0.0, 0.0)
		if beside:
			beside.queue_free()
		if stage != root:
			stage.queue_free()
		for eye in eyes:
			eye.queue_free()
		eyes.clear()
		see(true)
		camera.make_current()
		ClassDB.class_call_static("LiberaFxQuality", "set_tier", -1)
		var file := FileAccess.open(output.path_join(scene["name"] + ".json"), FileAccess.WRITE)
		if file: # else this scene has no record and is red by itself; the others still play
			file.store_string(JSON.stringify(record, "", true, true))
			file.close()
		else:
			push_error("FAIL: the record of %s cannot be written: %s" % [scene["name"], error_string(FileAccess.get_open_error())])
	print("PASS: ", scenes.size(), " scenes played")
	quit(0)


# What went wrong, or nothing.
func play(scene: Dictionary, fixtures: String, record: Dictionary) -> String:
	players = []
	holders = []
	places = []
	sources = {}
	receivers = {}
	bodies = {}
	probe = null
	heard = []
	signals = []
	errors = []
	var packages := {}
	stage = root
	if not current_scene: # as in a game, which changeScene replaces
		var first := Node.new()
		root.add_child(first)
		current_scene = first
	if scene.has("wrong"):
		return scene["wrong"]
	beside = null
	if scene["view"]["metres"] > 0:
		stage = studio(scene["view"])
	if scene["beside"]["metres"] > 0:
		beside = window(scene["beside"], stage.world_3d)
		await process_frame   # the cameras that draw are counted once a frame, and the scene before may have asked already
	if not scene["shared"].is_empty():
		probe = ClassDB.instantiate("LiberaPointSource")
		sources[""] = probe
		stage.add_child(probe)
	for effect in scene["effects"]:
		var bytes := FileAccess.get_file_as_bytes(fixtures.path_join(effect["effect"]))
		if effect["manualRoot"]:
			bytes[28] = 0
		var holder := Node3D.new()
		holders.append(holder)
		places.append(placed(effect) * Transform3D(Basis.from_scale(Vector3(effect["scale"][0], effect["scale"][1], effect["scale"][2])), Vector3()))
		holder.transform = places[-1]
		stage.add_child(holder)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		holder.add_child(player)
		if players.is_empty():
			player.signal_received.connect(func(event: RefCounted) -> void:
				if event.instance_id == "0":
					heard.append(event.name)
					signals.append([event.name] + Array(event.values)))
		players.append(player)
		player.failed.connect(func(_code: int, message: String) -> void: errors.append(message))
		if effect["interpolate"] != "" and player.set_render_interpolation(effect["interpolate"] == "on") != 0:
			return "Render Interpolation: " + player.get_gpu_error()
		for texture in effect["textures"]:
			var texels: Array = texture["texels"]
			var width := int(texture["width"])
			var image := Image.create_empty(width, texels.size() / 4 / width, false, Image.FORMAT_RGBA8 if texture["numbers"] else Image.FORMAT_RGBAF)
			for index in texels.size() / 4:
				var texel := Color(texels[index * 4], texels[index * 4 + 1], texels[index * 4 + 2], texels[index * 4 + 3])
				# Compatibility takes the numbers of every texture for sRGB, also of one with floats
				image.set_pixel(index % width, index / width, texel.linear_to_srgb() if not texture["numbers"] and RenderingServer.get_current_rendering_method() == "gl_compatibility" else texel)
			if texture["mips"] or texture["streamed"]:
				image.generate_mipmaps()
			var picture: Texture2D = ImageTexture.create_from_image(image)
			if texture["painted"]:
				var target := SubViewport.new()
				target.size = image.get_size()
				target.transparent_bg = true
				target.render_target_update_mode = SubViewport.UPDATE_ALWAYS
				var painting := TextureRect.new()
				painting.texture = picture
				target.add_child(painting)
				player.add_child(target)
				picture = target.get_texture()
			player.set_texture_binding(texture["identity"], picture)
		if RenderingServer.get_rendering_device() == null:
			# Compatibility shows a still Procedural Texture from the picture that an import makes (liberafx_texture_assets.gd)
			for texture: Dictionary in ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes):
				player.set_texture_binding("procedural:%s:%s" % [texture["node"], texture["content"]],
					ImageTexture.create_from_image(ClassDB.class_call_static("LiberaTextureAssets", "bake", bytes, texture["node"])))
		if effect["compute"]:
			player.topology_backend = 1 if effect["compute"] == "on" else 0
			player.skip_unseen_draws = false   # its ribbons are read, not looked at
		if effect["depth"]:   # before Play, whose first step reads it already
			var depth := PackedFloat32Array()
			depth.resize(64 * 64)
			depth.fill(5.0)
			var flat: bool = effect["orthographic"]
			if flat:
				for texel in 16 * 16:   # 8 m wide, with the step in the upper right corner
					depth[(texel >> 4) * 64 + 48 + (texel & 15)] = 4.5
			var zoom := -0.25 if flat else 1.0
			if not player.call("_test_set_scene_depth", depth, 64, 64, PackedFloat64Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 5]), zoom, zoom):
				return "Give the depth"
		for wanted in effect["meshes"]:
			if not bind_mesh(player, wanted):
				return "Bind the mesh " + wanted["identity"]
		for identity in effect["colored"]:
			var plain := ShaderMaterial.new()
			plain.shader = Shader.new()
			# As the Inspector shows a colour; the numbers of the effect are linear in any case (#647)
			plain.shader.code = "shader_type spatial; render_mode unshaded; uniform vec4 Color : source_color = vec4(1.0);
#include \"res://addons/liberafx/shaders/libera_color.gdshaderinc\"
void fragment() { ALBEDO = LiberaOutput(Color.rgb); }"
			if player.set_material_binding(identity, plain) != 0:
				return "Bind the material " + identity
		for identity in effect["glowing"]:
			var glow := StandardMaterial3D.new()
			glow.albedo_texture = filled(Color.BLACK)
			glow.emission_enabled = true
			glow.emission_texture = filled(Color(.4, .4, .4))
			if player.set_material_binding(identity, glow) != 0:
				return "Bind the material " + identity
		for identity in effect["lit"]:
			var white := StandardMaterial3D.new()
			white.metallic_specular = 0.0
			white.cull_mode = BaseMaterial3D.CULL_DISABLED
			if player.set_material_binding(identity, white) != 0:
				return "Bind the material " + identity
		for identity in effect["halved"]:
			var image := Image.create(64, 64, false, Image.FORMAT_RGBA8)
			image.fill_rect(Rect2i(0, 0, 32, 64), Color.WHITE)
			var half := StandardMaterial3D.new()
			half.albedo_texture = ImageTexture.create_from_image(image)
			if player.set_material_binding(identity, half) != 0:
				return "Bind the material " + identity
		if effect["spline"]:
			lay_spline(holder, effect["spline"], true)
		if effect["profile"]:
			bring_profile(player, effect["profile"])
		player.render_view = effect["showsTo"]
		if effect["whenFinished"]:
			player.when_finished = 1   # Hide
		player.autoplay = false
		var kept: String = effect["effect"] + str(bytes[28])   # effects of the same file share their asset, as in a game
		if not packages.has(kept):
			packages[kept] = PackageScript.new()
			packages[kept].package_bytes = bytes
		player.package = packages[kept]
		if effect["plays"] and player.play() != 0:
			return "Play: " + player.get_gpu_error()
		player.set_process_internal(false)
	for step in scene["steps"]:
		var player: Variant = players[int(step.get("of", 0))]
		var result := 0
		match step["what"]:
			"step":
				for frame in int(step["frames"]):
					if step.has("move"):
						var of := int(step["of"])
						places[of] = places[of] * Transform3D(turned(step["turn"], step["about"]), vector(step["move"]))
						holders[of].transform = places[of]
					if advance(step["seconds"]) != 0 and player.is_playing():
						return "Advance: " + player.get_gpu_error()
					if step["rendered"]:
						await process_frame
			"place":
				var of := int(step["of"])
				var size: Vector3 = vector(step["scale"]) if step["scale"] else places[of].basis.get_scale()
				places[of] = placed(step) * Transform3D(Basis.from_scale(size.abs()), Vector3())
				holders[of].transform = places[of]
			"giveMeshes":
				for wanted in step["meshes"]:
					if not bind_mesh(player, wanted):
						return "Bind the mesh " + wanted["identity"]
			"reportJump":
				player.report_owner_jump(int(step["kind"]))
			"reportDiscontinuity":
				player.report_owner_discontinuity(placed(step["ends"][0]), placed(step["ends"][1]), int(step["kind"]))
			"newParent":
				var other := Node3D.new()
				other.transform = placed(step)
				stage.add_child(other)
				holders.append(other)
				player.reparent(other, false)
			"carry":
				var hand := Node3D.new()
				stage.add_child(hand)
				holders.append(hand)
				player.get_parent().reparent(hand)
			"publish":
				publish(step)
				await process_frame   # it publishes in the frames of the engine
			"moveSource":
				sources[step["source"]].position = vector(step["position"])
				if sources[step["source"]].is_class("LiberaFieldSource"):
					await process_frame
			"removeSource":
				var field: bool = sources[step["source"]].is_class("LiberaFieldSource")
				sources[step["source"]].queue_free()
				sources.erase(step["source"])
				if field:
					await process_frame
			"fieldSource":
				var field: Node3D = ClassDB.instantiate("LiberaFieldSource")
				sources[step["source"]] = field
				field.tags = PackedStringArray(step["tags"])
				field.radius = step["radius"]
				field.strength = step["strength"]
				var c: Array = step["channels"]
				field.channels = Vector4(c[0], c[1], c[2], c[3])
				field.position = vector(step["position"])
				stage.add_child(field)
				await process_frame   # effects see it in the frames of the engine
			"changeField":
				var field: Node3D = sources[step["source"]]
				field.enabled = step["on"]
				var ignored: Array[NodePath] = []
				if step["index"] >= 0:
					ignored.append(field.get_path_to(players[step["index"]]))
				field.ignored_effects = ignored
				if step["kind"] == 1:
					var skeleton := Skeleton3D.new()
					stage.add_child(skeleton)
					holders.append(skeleton)
					skeleton.add_bone("Palm")
					skeleton.set_bone_pose_position(0, vector(step["position"]))
					field.skeleton = field.get_path_to(skeleton)
				field.bones = PackedStringArray([[], ["Palm"], ["NoSuchBone"]][int(step["kind"])])
				await process_frame
			"receiver":
				var receiver: Node3D = ClassDB.instantiate("LiberaFieldReceiver")
				receiver.tags = PackedStringArray(step["tags"])
				stage.add_child(receiver)
				receivers[step["source"]] = [receiver, step["points"].map(func(point: Dictionary) -> Vector3: return vector(point["numbers"]))]
			"body":
				var body := RigidBody3D.new()
				bodies[step["source"]] = body
				body.position = vector(step["position"])
				body.mass = 5
				body.gravity_scale = 0
				body.linear_damp_mode = RigidBody3D.DAMP_MODE_REPLACE
				body.can_sleep = false
				var ball := CollisionShape3D.new()
				ball.shape = SphereShape3D.new()
				ball.shape.radius = 0.25
				body.add_child(ball)
				body.center_of_mass_mode = RigidBody3D.CENTER_OF_MASS_MODE_CUSTOM
				body.center_of_mass = vector(step["scale"])
				if step["tags"]:
					var feels: Node3D = ClassDB.instantiate("LiberaFieldReceiver")
					feels.tags = PackedStringArray(step["tags"])
					feels.force_scale = 0
					body.add_child(feels)
					receivers[step["source"]] = [feels, []]
				stage.add_child(body)
				await physics_frame
				await physics_frame   # now others can find it
				await process_frame
			"physicsRate":
				Engine.physics_ticks_per_second = int(step["frames"])
			"hide":
				player.get_parent().visible = step["how"] != "owner"
				player.visible = step["how"] != "effect"
			"picture":
				for frame in 2:
					await process_frame
				await RenderingServer.frame_post_draw
				for seen in [stage, beside] if beside else [stage]:
					var name: String = scene["name"] + "." + step["name"] + (" beside" if seen == beside else "")
					var image: Image = load("res://liberafx_test_capture.gd").save(seen.get_texture().get_image(), name)
					image.convert(Image.FORMAT_RGB8)
					var texels := FileAccess.open(folder.path_join(name + ".rgb"), FileAccess.WRITE)
					if not texels:
						return "Write the picture %s: %s" % [name, error_string(FileAccess.get_open_error())]
					texels.store_buffer(image.get_data())
					texels.close()
			"look":
				aim((beside if step["on"] else stage).get_camera_3d(), step["view"])
			"spline":
				lay_spline(player.get_parent(), step["knots"], step["on"])
			"water":
				var wrong := keep_water(player, step["kind"] == "Fluid 2D", folder.path_join(scene["name"] + "." + step["name"] + ".water"))
				if wrong:
					return wrong
			"sun":
				shine(stage.find_children("*", "DirectionalLight3D", true, false)[0], step["position"])
			"camera":
				see(step["on"])
				await process_frame   # the views are looked up once a frame
			"finish":
				if player.finish(step["seconds"]) != 0:
					return "Finish: " + player.get_gpu_error()
			"stop":
				player.stop()
			"restart":
				result = player.restart()
				player.set_process_internal(false)
			"pause":
				player.set_paused(step["on"])
				player.set_process_internal(false) # going on turns it on, and the steps are made by hand
			"timeScale":
				result = player.set_time_scale(step["seconds"])
			"interpolate":
				if player.set_render_interpolation(step["on"]) != 0:
					return "Render Interpolation: " + player.get_gpu_error()
			"tier":
				ClassDB.class_call_static("LiberaFxQuality", "set_tier", int(step["tier"]))
			"lose":
				player._test_lose_fluid_readbacks(int(step["frames"]))
			"box":
				var box := MeshInstance3D.new()
				box.mesh = BoxMesh.new()
				box.position = vector(step["position"])
				box.scale = Vector3(step["scale"][0], step["scale"][1], step["scale"][2])
				stage.add_child(box)
				holders.append(box)
			"changeScene":
				var before := current_scene
				current_scene = null
				if before: before.queue_free()
				var next := Node.new()
				root.add_child(next)
				current_scene = next
			"effectCamera":
				var own := Camera3D.new()
				stage.add_child(own)
				eyes.append(own)
				aim(own, step["view"])
				player.camera_path = player.get_path_to(own)
			"otherCamera":
				var next := Camera3D.new()
				stage.add_child(next)
				eyes.append(next)
				aim(next, step["view"])
				next.make_current()
			"profile":
				bring_profile(player, step["source"])
			"takeOut":
				if step["on"]:
					holders[int(step["of"])].remove_child(player)
				else:
					holders[int(step["of"])].add_child(player)
			"losePackage":
				player.package = null
			"unload":
				var gone: Resource = player.package
				for other in players:
					if other.package == gone:
						other.package = null
				packages.erase(packages.find_key(gone))
			"countPools":
				result = player.get_prepared_pool_statistics()["pools"]
			"prepare":
				result = player.prewarm(int(step["frames"]), 1)
			"play":
				result = player.play()
				player.set_process_internal(false)
			"set":
				result = player.set_property(step["name"], numbers(step))
			"setPlace":
				var place := vector(step["position"])
				result = player.set_property(step["name"], place) if not step["how"] else player.set_property_spatial(step["name"],
					{"place": 0, "direction": 2}[step["how"]], PackedFloat64Array([place.x, place.y, place.z]))
			"clear":
				result = player.clear_property(step["name"]) if step["name"] else player.clear_properties()
			"setInitial":
				result = player.set_initial_property(step["name"], numbers(step))
			"clearInitial":
				result = player.clear_initial_property(step["name"])
			"setInstance":
				for group in scene["effects"][0]["instances"]:
					if group["role"] == step["role"]:
						var living := instances(player, group["node"])
						result = player.set_instance_property(group["node"], living[step["index"]] if step["index"] >= 0 else living.max() + 100, step["name"],
							PackedFloat64Array(step["numbers"]))
			"signalAt":
				result = player.send_signal(step["name"], vector(step["position"]))
			"signal":
				result = player.send_signal(step["name"], numbers(step)) if step["numbers"] else player.send_signal(step["name"])
			"untilFinished":
				var frames := 0
				while player.is_playing() and frames < int(step["frames"]):
					advance(1.0 / 60)
					frames += 1
				record["frames"][step["name"]] = frames
			"read":
				var found := {"effects": [], "heard": heard.duplicate(), "signals": signals.duplicate(), "published": {}, "instances": {}, "births": {}, "topologies": {}, "blended": {}, "felt": {}, "bodies": {}, "pushes": 0, "cpu": {}, "gpu": {}, "shared": {},
					"dangling": Array(probe.get_unpublished_shared_point_names()) if probe else []}
				for name in receivers:
					var receiver: Node3D = receivers[name][0]
					found["pushes"] = receiver.get_last_physics_event_count()
					if not receivers[name][1]:   # it feels now what it feels in a step of the physics
						receiver.notification(Node.NOTIFICATION_INTERNAL_PHYSICS_PROCESS)
					var samples: Array = receivers[name][1].map(func(at: Vector3) -> Dictionary: return receiver.query_at(at))
					found["felt"][name] = (samples if samples else [receiver.get_last_sample()]).map(func(sample: Dictionary) -> Array:
						var force: Vector3 = sample["force"]
						return [sample["count"], sample["influence"], force.x, force.y, -force.z])
				for name in bodies:
					var speed: Vector3 = bodies[name].linear_velocity
					found["bodies"][name] = [speed.x, speed.y, -speed.z]
				for name in scene["shared"]:
					var stats: Dictionary = probe.get_shared_point_stats(name)
					found["shared"][name] = [int(stats.get("publishers", 0)), int(stats.get("points", 0)), int(stats.get("readers", 0))]
				for index in players.size():
					var wrong := read(players[index], scene["effects"][index], step["onlyIds"], found)
					if wrong:
						return wrong
				record["reads"][step["name"]] = found
			_:
				return "This player does not know the step " + step["what"]
		if step.get("answer", ""):
			record["answers"][step["answer"]] = result
		elif result != 0:
			return "%s %s: %s" % [step["what"], step.get("name", ""), player.get_gpu_error()]
	return ""


# All effects go on together.
func advance(seconds: float) -> int:
	var playing := players.filter(func(player: Variant) -> bool: return player.is_playing())
	if playing.size() < 2:
		return playing[0]._advance(seconds) if playing else 0
	return playing[0]._advance_together(playing.slice(1), seconds)


func read(player: Variant, effect: Dictionary, only_ids: bool, found: Dictionary) -> String:
	var values := {}
	for name in effect["values"]:
		var value: Variant = player.get_property(name)
		values[name] = [] if value == null else Array(value) if value is PackedFloat64Array else [value.x, value.y, value.z] if value is Vector3 else [float(value)]
	var nodes := {}
	for wanted in effect["nodes"]:
		nodes[wanted["role"]] = Array(player._read_value(wanted["node"]))
	var stats: Dictionary = player.get_render_stats()
	var fluids := []
	var points := []
	var gathers := []
	var simulated := []
	var topology: Dictionary = player.get_topology_ribbons() if effect["compute"] and player.is_playing() else {}
	if effect["fluids"] and player.is_playing():
		for field in player._test_fluid_fields():
			if field.has("grids"):
				fluids.append({"kind": field["kind"], "grids": int(field["grids"]), "deliveries": field["deliveries"], "speed": field["max_speed"], "texture": field.get("map", 0)})
		for field in player._test_fluid_fields() + player._test_particle_fields():
			if field.has("points"):
				points.append(int(field["points"]))
		for field in player._test_particle_fields():
			if field.has("grids"):
				gathers.append(int(field["grids"]))
		simulated = player._test_fluid_times()
	found["effects"].append({"drawn": int(stats.get("ribbon_vertices", 0)) + stats.get("cpu_metaballs", []).reduce(func(sum: int, ball: Dictionary) -> int: return sum + int(ball["vertices"]), 0), "fluids": fluids, "points": points, "gathers": gathers, "simulated": simulated, "ribbons": Marshalls.raw_to_base64(topology["vertices"].to_byte_array()) if topology.get("vertices") else "",
		"joined": [int(topology.get("compute_updates", 0)), int(topology.get("cpu_updates", 0))], "particles": int(player.get_statistics().get("cpu_particles", 0)), "draws": int(stats.get("cpu_draws", 0)), "unborn": int(player.get_statistics().get("counters", {}).get("gpuEventSpawns", {}).get("value", 0)), "playing": player.is_playing(), "error": player.get_gpu_error(), "time": player.get_effect_time(), "blend": player.get_render_blend(),
		"together": int(stats.get("simulation_shared_frame_effects", 0)), "values": values, "nodes": nodes})
	for group in effect["instances"]:
		found["instances"][group["role"]] = instances(player, group["node"]).map(func(id: int) -> Dictionary:
			var row := {}
			for name in group["values"]:
				row[name] = Array(player.get_instance_property(group["node"], id, name))
			return row)
	if not player.is_playing():
		for role in effect["published"]:
			found["published"][role] = []
		for wanted in effect["cpu"]:
			found["cpu"][wanted["role"]] = []
		for wanted in effect["gpu"]:
			found["gpu"][wanted["role"]] = []
		return ""
	for wanted in effect["cpu"]:
		var cpu: PackedFloat64Array = player.call("_test_read_cpu_particles", wanted["node"])
		var rows := []
		for index in cpu.size() / 10:
			rows.append([cpu[index * 10]] if only_ids else Array(cpu.slice(index * 10, index * 10 + 10)))
		found["cpu"][wanted["role"]] = rows
	var taken := {}
	for wanted in effect["gpu"]:
		for emitter in 16:   # also the systems that nobody asked for
			var gpu: Dictionary = player.call("_test_read_gpu_particles", emitter)
			if gpu.get("result", -1) != 0:
				break
			var state: PackedByteArray = (gpu["state"] as PackedFloat32Array).to_byte_array()
			if taken.has(emitter) or wanted["capacity"] != 0 and GpuParticles.count(state) != int(wanted["capacity"]):
				continue
			taken[emitter] = true
			var words: PackedByteArray = gpu.get("spawn_state", PackedByteArray())
			if words.size() == 64:
				found["births"][wanted["role"]] = [words.decode_u32(12), words.decode_u32(32), words.decode_u32(20)]
			var rows := []
			for slot in GpuParticles.count(state):
				if not GpuParticles.alive(state, slot):
					continue
				var p := GpuParticles.position(state, slot)
				var c := GpuParticles.color(state, slot)
				var s := GpuParticles.size(state, slot)
				var v := GpuParticles.velocity(state, slot)
				rows.append([slot + 1] if only_ids else [slot + 1, p.x, p.y, p.z, c.x, c.y, c.z, c.w, s.x, s.y, v.x, v.y, v.z])
			found["gpu"][wanted["role"]] = rows
			if wanted["role"] in effect["topologies"]:
				var lines := []
				while lines.is_empty() or lines.size() < lines[0]["topologies"]:
					var line: Dictionary = player.call("_test_read_gpu_topology", emitter, lines.size())
					if line.get("result", -1) != 0:
						return "Read the joined line: " + str(line.get("error", ""))
					lines.append({"topologies": line["topologies"], "counters": Array(line["counters"]).slice(0, 6), "drawn": Array(line["published"]).slice(0, 6),
						"points": Marshalls.raw_to_base64((line["points"] as PackedFloat32Array).to_byte_array())})
				found["topologies"][wanted["role"]] = lines
				var drawn: PackedByteArray = gpu.get("drawn", PackedByteArray())
				if drawn:
					found["blended"][wanted["role"]] = range(GpuParticles.count(drawn)).filter(func(slot: int) -> bool: return GpuParticles.alive(drawn, slot)).map(
						func(slot: int) -> Array: return Array([GpuParticles.position(drawn, slot)]).map(func(p: Vector3) -> Array: return [p.x, p.y, p.z])[0])
			if wanted["role"] in effect["published"]:
				var sets: Dictionary = player.call("_test_read_gpu_point_sets", emitter)
				if sets.get("result", -1) != 0:
					return "Read the published points: " + str(sets.get("error", ""))
				found["published"][wanted["role"]] = sets["publishes"].map(func(item: Dictionary) -> Dictionary:
					var region: PackedByteArray = item["region"]
					var reference: PackedByteArray = item["reference"]
					if region.decode_u32(0) == 0 and reference.decode_u32(0) == 0 and region.size() == reference.size():
						region = region.slice(0, 32)
						reference = reference.slice(0, 32)
					return {"events": item["events"], "joined": item["topology"] >= 0, "primitives": item["primitives"], "points": item["points"], "queued": item.get("queued", 0), "handedOver": item["handed_over"],
						"region": Marshalls.raw_to_base64(region), "reference": Marshalls.raw_to_base64(reference)})
			break
		if not found["gpu"].has(wanted["role"]):
			return "no GPU system of %d particles" % wanted["capacity"]
	return ""


# An empty black world with a sun straight above, and the camera of the pictures.
func studio(view: Dictionary) -> SubViewport:
	var made := window(view, World3D.new())
	var light := DirectionalLight3D.new()
	made.add_child(light)
	light.visible = not view["sun"].is_empty()
	light.shadow_enabled = view["shadows"]
	if light.visible:
		shine(light, view["sun"])
	if view["ground"] or view["white"]:
		var plane := PlaneMesh.new()
		plane.size = Vector2(1, 30)
		var black := StandardMaterial3D.new()
		black.albedo_color = Color.WHITE if view["white"] else Color.BLACK
		black.specular_mode = BaseMaterial3D.SPECULAR_DISABLED
		black.metallic_specular = 0.0
		plane.material = black
		for strip in range(-15, 15):   # the mobile renderer draws up to 8 decals on one mesh
			var ground := MeshInstance3D.new()
			ground.mesh = plane
			ground.position.x = strip + 0.5
			made.add_child(ground)
	var plain := Environment.new()
	plain.background_mode = Environment.BG_COLOR
	plain.background_color = Color.BLACK
	plain.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	plain.ambient_light_color = Color.BLACK
	plain.ambient_light_energy = 0.0
	plain.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	plain.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	plain.fog_enabled = view["fog"] > 0
	plain.fog_density = view["fog"]
	plain.fog_light_color = Color(0.5, 0, 0).linear_to_srgb()
	plain.fog_sky_affect = 0.0
	made.world_3d.environment = plain
	return made


# A camera that looks at a world.
func window(view: Dictionary, world: World3D) -> SubViewport:
	var made := SubViewport.new()
	made.size = Vector2i(view["size"], view["size"])
	made.world_3d = world
	made.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(made)
	var eye := Camera3D.new()
	eye.projection = Camera3D.PROJECTION_ORTHOGONAL
	made.add_child(eye)
	aim(eye, view)
	eye.make_current()
	if view["shows"]:
		eye.cull_mask = 0
		eye.add_to_group("libera_view_" + view["shows"])
	return made


func aim(eye: Camera3D, view: Dictionary) -> void:
	eye.projection = Camera3D.PROJECTION_PERSPECTIVE if view["fov"] > 0 else Camera3D.PROJECTION_ORTHOGONAL
	eye.near = 0.05
	# For such a camera Godot lays the map of the shadows over all that it can see, whatever the light says: over 4 km a small thing is not in it.
	eye.far = 2 * vector(view["eye"]).distance_to(vector(view["at"])) if view["shadows"] else 4000
	if view["fov"] > 0:
		var away := vector(view["eye"]).distance_to(vector(view["at"]))
		eye.fov = view["fov"]
		eye.near = maxf(0.05, away - 4 * view["metres"])
		eye.far = away + maxf(4000, 4 * view["metres"])
	eye.size = view["metres"]
	eye.look_at_from_position(vector(view["eye"]), vector(view["at"]), vector(view["up"]))


# The node brings this platform profile, or none.
func bring_profile(player: Variant, text: String) -> void:
	if not text:
		player.runtime_profile = ""
		return
	var file := FileAccess.open("user://engine_tests_%d.lfxprofile" % players.find(player), FileAccess.WRITE)
	file.store_string(text)
	file.close()
	player.runtime_profile = file.get_path()


func bind_mesh(player: LiberaFxEffect, wanted: Dictionary) -> bool:
	if wanted["shape"] == "painted":
		return player.set_mesh_binding(wanted["identity"], painted()) == 0
	var shape: PrimitiveMesh = {"cube": BoxMesh, "cone": CylinderMesh, "plane": PlaneMesh, "bare": BoxMesh}[wanted["shape"]].new()
	if shape is CylinderMesh:
		shape.top_radius = 0.0
		shape.height = 1.0
	if shape is PlaneMesh:
		shape.size = Vector2.ONE
	var white := StandardMaterial3D.new()
	white.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED   # a model that is flat has no normals for a light
	if wanted["shape"] != "bare":
		shape.material = white
	return player.set_mesh_binding(wanted["identity"], shape) == 0


# Two strips of the ground with a vertex colour each. The corners have the same order in every engine; z is -z here.
func painted() -> ArrayMesh:
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array()
	arrays[Mesh.ARRAY_NORMAL] = PackedVector3Array()
	arrays[Mesh.ARRAY_COLOR] = PackedColorArray()
	arrays[Mesh.ARRAY_INDEX] = PackedInt32Array([0, 2, 1, 0, 3, 2, 4, 6, 5, 4, 7, 6])
	for strip in [[-0.5, Color(0.25, 0, 0)], [0.1, Color(0.5, 0.25, 0.75)]]:
		for corner in [Vector2(0, 0.5), Vector2(0.4, 0.5), Vector2(0.4, -0.5), Vector2(0, -0.5)]:
			arrays[Mesh.ARRAY_VERTEX].append(Vector3(strip[0] + corner.x, 0, corner.y))
			arrays[Mesh.ARRAY_NORMAL].append(Vector3.UP)
			arrays[Mesh.ARRAY_COLOR].append(strip[1])
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


# The spline of this owner, which gets one if it has none.
func lay_spline(holder: Node3D, knots: Array, closed: bool) -> void:
	var there := holder.find_children("*", "Path3D", false, false)
	var path: Path3D = there[0] if there else Path3D.new()
	var curve: Curve3D = path.curve if there else Curve3D.new()
	curve.clear_points()
	for knot in knots:
		curve.add_point(vector(knot["point"]), vector(knot["before"]), vector(knot["after"]))
	curve.closed = closed
	if not there:
		path.curve = curve
		holder.add_child(path)


# The sun shines along this direction of the effect.
func shine(light: DirectionalLight3D, along: Array) -> void:
	var way := vector(along).normalized()
	light.basis = Basis.looking_at(way, Vector3.UP if absf(way.y) < 0.9 else Vector3.BACK)


# The cells of the only fluid of this kind: the part that is water, then the speed along x and y. 2D: the part is w of the dye; 3D: z of the
# second half of the published numbers.
func keep_water(player: Variant, flat: bool, path: String) -> String:
	var fields: Dictionary = player._test_read_fluid_fields() if flat else player._test_read_fluid_3d()
	if int(fields.get("result", -1)) != 0:
		return "Read the water: " + str(fields.get("error", ""))
	var cells := int(fields["width"]) * int(fields["height"]) * (1 if flat else int(fields["depth"]))
	var parts: PackedFloat32Array = fields["dye"] if flat else fields["published"]
	var motion: PackedFloat32Array = fields["velocity"] if flat else fields["published"]
	var start := 3 if flat else cells * 4 + 2
	var words := PackedFloat32Array()
	for index in cells:
		words.append_array([parts[start + index * 4], motion[index * 4], motion[index * 4 + 1]])
	var kept := FileAccess.open(path, FileAccess.WRITE)
	if not kept:
		return "Write the water %s: %s" % [path, error_string(FileAccess.get_open_error())]
	kept.store_buffer(PackedInt32Array([fields["width"], fields["height"], 1 if flat else fields["depth"]]).to_byte_array())
	kept.store_buffer(words.to_byte_array())
	kept.close()
	return ""


# What the plugin warns of, while a scene plays.
class Warnings extends Logger:
	var told := []
	var lock := Mutex.new()

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool, _error_type: int,
			_script_backtraces: Array[ScriptBacktrace]) -> void:
		var text := rationale if rationale else code
		if not text.contains("LIBERA FX"):
			return
		lock.lock()
		told.append(text)
		lock.unlock()


func see(on: bool) -> void:
	if on and not camera.is_inside_tree():
		root.add_child(camera)
		camera.make_current()
	elif not on and camera.is_inside_tree():
		root.remove_child(camera)


func numbers(step: Dictionary) -> Variant:
	return step["numbers"][0] if step["numbers"].size() == 1 else PackedFloat64Array(step["numbers"])


func instances(player: Variant, group: String) -> Array:
	return range(1, 65).filter(func(id: int) -> bool: return player.get_instance_target(group, id) != 0)


func publish(step: Dictionary) -> void:
	var source: Variant = ClassDB.instantiate("LiberaPointSource")
	sources[step["source"]] = source
	source.shared_name = step["shared"]
	source.position = vector(step["position"])
	root.add_child(source)
	var points := PackedVector3Array()
	for point in step["points"]:
		points.append(vector(point["numbers"]))
	if step["how"] == "world":
		source.set_world_points(points)
	elif step["how"] == "local":
		var local := PackedVector3Array()
		for point in points:
			local.append(point - source.position)
		source.local_points = local
	else:
		source.include_children = true
		for point in points:
			var child := Node3D.new()
			source.add_child(child)
			child.global_position = point
	for attribute in step["attributes"]:
		var values := []
		for row in attribute["rows"]:
			var n: Array = row["numbers"]
			match attribute["name"]:
				"Velocity", "Normal": values.append(vector(n))
				"Rotation": values.append(turned(n[0], [n[1], n[2], n[3]]).get_rotation_quaternion())
				"Radius": values.append(n[0])
				_: values.append(Vector4(n[0], 0, 0, 0))
		source.set_point_attribute(attribute["name"], values)


func filled(color: Color) -> ImageTexture:
	var image := Image.create(4, 4, false, Image.FORMAT_RGBA8)
	image.fill(color)
	return ImageTexture.create_from_image(image)


func turned(degrees: float, about: Array) -> Basis:
	return Basis(vector(about).normalized(), -deg_to_rad(degrees))


func placed(at: Dictionary) -> Transform3D:
	return Transform3D(turned(at["turn"], at["about"]), vector(at["position"]))


# From the axes of the effect: Godot's Z points the other way, and so a turn goes the other way too.
func vector(numbers: Array) -> Vector3:
	return Vector3(numbers[0], numbers[1], -numbers[2])
