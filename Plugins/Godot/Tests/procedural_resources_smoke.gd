extends SceneTree

class WarningLog:
	extends Logger
	var lock := Mutex.new()
	var lines: Array[String] = []

	func _log_error(_function: String, _file: String, _line: int, code: String, rationale: String, _editor_notify: bool,
			_error_type: int, _script_backtraces: Array[ScriptBacktrace]) -> void:
		lock.lock()
		lines.append(code + " " + rationale)
		lock.unlock()

	func count(text: String) -> int:
		lock.lock()
		var found := lines.filter(func(line: String) -> bool: return line.contains(text)).size()
		lock.unlock()
		return found

func _initialize() -> void:
	run.call_deferred()

func require(condition: bool, message: String) -> bool:
	if not condition:
		push_error(message)
		quit(1)
	return condition

# Without this a file that smokes.json does not copy looks like an effect that cannot play, with an empty error text.
func is_there(sample: String) -> bool:
	return require(FileAccess.file_exists("res://" + sample + ".lfxp"), "The package " + sample + ".lfxp is not there: is it in the files of this smoke in smokes.json?")

func capture(viewport: SubViewport, name := "viewport") -> Image:
	await process_frame
	await RenderingServer.frame_post_draw
	return load("res://liberafx_test_capture.gd").save(viewport.get_texture().get_image(), name)

func colored(image: Image) -> int:
	var count := 0
	for y in range(image.get_height()):
		for x in range(image.get_width()):
			var c := image.get_pixel(x, y)
			if max(c.r, max(c.g, c.b)) > 0.02:
				count += 1
	return count

# #192: five Sweeps in one model. The mesh that is drawn has the vertices that Core gives in the editor, in the same order
# (Godot's forward is -Z). SplineBeam follows a Path3D, which moves while it plays: one Sweep.
func has_core_vertices(viewport: SubViewport, output: String, sample: String) -> bool:
	var wanted := PackedVector3Array()
	for at in numbers("res://" + sample + ".vertices.txt"):
		wanted.append(Vector3(at[0], at[1], -at[2]))
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if not is_there(sample):
		return false
	if not require(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, "Cannot play " + sample + ": " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	var knots := numbers("res://" + sample + ".knots.txt") if sample == "SplineBeam" else []
	var path := Path3D.new()
	path.curve = Curve3D.new()
	for knot in knots:
		path.curve.add_point(Vector3(knot[0], knot[1] + 0.5, 0), Vector3(knot[3], knot[4], -knot[5]), Vector3(knot[6], knot[7], -knot[8]))
	owner.add_child(path)
	for i in range(10):
		if i == 5:
			for k in range(knots.size()):
				path.curve.set_point_position(k, Vector3(knots[k][0], knots[k][1], -knots[k][2]))
		if not require(player._advance(0.02) == 0, "Cannot advance " + sample):
			return false
	var drawn: Image = await capture(viewport, sample)
	drawn.save_png(output + "/" + sample + ".png")
	if not require(colored(drawn) > 20, sample + " produced no visible pixels"):
		return false
	var apart := INF
	# A Direct Draw (SplineBeam) has no node, GPU particles (SweepShapes) have one.
	var found: Array = player._test_read_model_vertices()
	for node in root.find_children("*", "MultiMeshInstance3D", true, false):
		if node.multimesh != null and node.multimesh.mesh != null and node.multimesh.mesh.get_surface_count() != 0:
			found.append(node.multimesh.mesh.surface_get_arrays(0)[Mesh.ARRAY_VERTEX])
	for made: PackedVector3Array in found:
		if made.size() != wanted.size():
			continue
		var most := 0.0
		for i in range(made.size()):
			most = maxf(most, (made[i] - made[0]).distance_to(wanted[i] - wanted[0])) # all moved by the model's pivot
		apart = minf(apart, most)
	print("LIBERAFX SWEEP VERTICES ", sample, " ", wanted.size(), " apart ", apart)
	if not require(wanted.size() > 0 and apart < 1e-5, sample + ": a vertex is not where Core puts it: " + str(apart)):
		return false
	player.stop()
	owner.queue_free()
	await process_frame
	return true

func numbers(file: String) -> Array:
	return Array(FileAccess.get_file_as_string(file).split("\n", false)).map(func(line: String) -> PackedFloat64Array:
		return line.strip_edges().split_floats(" "))

# #348: for each kind of tile a material and a baked texture that compare the cell values of tiles with those of Core: green where they are the same, red
# where not (Tests/TileCellFixture.cs).
func has_core_tile_cells(viewport: SubViewport, output: String, sample: String) -> bool:
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if not is_there(sample):
		return false
	if not require(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, "Cannot play " + sample + ": " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	if not require(player._advance(0.1) == 0, "Cannot advance " + sample):
		return false
	var drawn: Image = await capture(viewport, sample)
	drawn.save_png(output + "/" + sample + ".png")
	var same := 0
	var other := 0
	for y in range(drawn.get_height()):
		for x in range(drawn.get_width()):
			var c := drawn.get_pixel(x, y)
			if c.g > 0.2 and c.g > c.r * 1.5:
				same += 1
			if c.r > 0.2:
				other += 1
	print("LIBERAFX ", sample, " green ", same, " red ", other)
	player.stop()
	owner.queue_free()
	await process_frame
	return require(same > 1000 and other == 0, "%s has not the numbers of Core: %d green and %d red pixels" % [sample, same, other])

# #410: a ball that is red where Fresnel is above 0.4. How much of it is red follows from the camera (Tests/FresnelFixture.cs); from
# its middle every back face is looked at straight.
# #356: the balls with textures are green everywhere while the material reads the right picture from each of 5 or 12 textures.
func has_fresnel(viewport: SubViewport, camera: Camera3D, output: String, sample: String) -> bool:
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if not is_there(sample):
		return false
	var bytes := FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")
	if RenderingServer.get_rendering_device() == null:
		give_pictures(player, bytes) # #391
	if not require(player._play_package(bytes) == 0, "Cannot play " + sample + ": " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	if not require(player._advance(0.1) == 0, "Cannot advance " + sample):
		return false
	camera.rotation = Vector3.ZERO
	camera.fov = 100.0
	camera.near = 0.01
	for view in [["orthographic", 5.0, 0.36], ["perspective", 1.5, 0.503], ["inside", 0.0, 0.0]]:
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL if view[0] == "orthographic" else Camera3D.PROJECTION_PERSPECTIVE
		camera.position = Vector3(0, 0, view[1])
		await process_frame
		var drawn: Image = await capture(viewport, sample + "-" + view[0])
		drawn.save_png(output + "/" + sample + "-" + view[0] + ".png")
		var green := 0
		var red := 0
		for y in range(drawn.get_height()):
			for x in range(drawn.get_width()):
				var c := drawn.get_pixel(x, y)
				if c.r > 0.2:
					red += 1
				elif c.g > 0.2:
					green += 1
		var part := float(red) / maxf(green + red, 1.0)
		print("LIBERAFX ", sample, " ", view[0], " green ", green, " red ", red, " part ", part)
		var wanted: float = view[2] if sample == "FresnelBall" else 0.0
		if not require(green + red > 5000 and absf(part - wanted) < 0.02, "%s, %s: %f of the ball is red, not %f" % [sample, view[0], part, wanted]):
			return false
	player.stop()
	owner.queue_free()
	await process_frame
	return true

# #490: a ball that is red, green and blue where the X, Y and Z of its normal in LIBERA's axes of the world are above 0.3 (Tests/FresnelFixture.cs). The
# expected colour of a pixel follows from where its ray meets the ball. Turning or mirroring the owner changes nothing; from inside one sees the other side.
# SurfaceNormalBallCamera has the axes of the camera instead: right and up in the picture, and towards the viewer.
# BentNormalBall has a picture in the Normal slot of its material that leans by (0.6, 0.3) along U and V, BentNormalBallWorld a direction in the world: its own
# normal as (y, z, x). A normal that would point away from the camera stops at the rim.
func bent_normal(sample: String, own: Vector3, place: Vector3, basis: Basis, along: Vector3) -> Vector3:
	var bent := Vector3(own.y, -own.z, -own.x) # (y, z, x) in LIBERA's axes, whose Z is Godot's -Z
	if sample == "BentNormalBall":
		# The ways of U and V on the ball that Core makes, at this place in the owner's own axes.
		var u := basis * Vector3(place.z, 0, -place.x).normalized()
		var v := basis * (Vector3.UP - place * place.y).normalized()
		bent = own * 0.7416 + u * 0.6 + v * 0.3
	var away := bent.dot(-along)
	if away < 0.0:
		bent += along * away
	return Vector3.ZERO if bent.length() < 0.15 else bent.normalized() # looks straight away: every way to the rim is as good

func has_surface_normal(viewport: SubViewport, camera: Camera3D, output: String, sample: String) -> bool:
	var of_camera := sample.ends_with("Camera")
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if not is_there(sample):
		return false
	if not require(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, "Cannot play " + sample + ": " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	camera.near = 0.01
	var turned := Basis(Vector3(1, 2, 3).normalized(), 0.7)
	var straight := Vector3(0, 0, 1)
	var aslant := Vector3(1.6, 1.2, -1.8)
	for view in [["front", straight * 3.0, 60.0, Basis.IDENTITY], ["aslant", aslant, 60.0, Basis.IDENTITY], ["turned", aslant, 60.0, turned],
			["mirrored", aslant, 60.0, turned * Basis.from_scale(Vector3(-1, 1, 1))], ["orthographic", aslant, 0.0, turned], ["inside", straight * 0.001, 100.0, turned]]:
		owner.basis = view[3]
		if not require(player._advance(0.1) == 0, "Cannot advance " + sample):
			return false
		camera.projection = Camera3D.PROJECTION_ORTHOGONAL if view[2] == 0.0 else Camera3D.PROJECTION_PERSPECTIVE
		if view[2] > 0.0:
			camera.fov = view[2]
		camera.look_at_from_position(view[1], Vector3.ZERO, Vector3.UP)
		await process_frame
		var drawn: Image = await capture(viewport, sample + "-" + view[0])
		drawn.save_png(output + "/" + sample + "-" + view[0] + ".png")
		var right := 0
		var wrong := 0
		for y in range(0, drawn.get_height(), 2):
			for x in range(0, drawn.get_width(), 2):
				var pixel := Vector2(x + 0.5, y + 0.5)
				var from := camera.project_ray_origin(pixel)
				var along := camera.project_ray_normal(pixel)
				var middle := from.dot(along)
				var inside := from.length() < 0.5
				var root_of := middle * middle - from.length_squared() + 1.0
				if root_of < 0.05: # beside the ball, or at its rim
					continue
				var normal := from + along * (-middle + (1.0 if inside else -1.0) * sqrt(root_of))
				var place := owner.basis.inverse() * normal
				if inside:
					normal = -normal
				if sample.begins_with("Bent"):
					if absf(place.y) > 0.9: # U has no way at the poles
						continue
					normal = bent_normal(sample, normal, place, owner.basis, along)
					if normal == Vector3.ZERO:
						continue
				var expected := normal * camera.global_basis if of_camera else Vector3(normal.x, normal.y, -normal.z) # Godot's Z looks back
				var near_edge := false
				for axis in 3:
					near_edge = near_edge or absf(expected[axis] - 0.3) < 0.04
				if near_edge:
					continue
				var c := drawn.get_pixel(x, y)
				if (c.r > 0.5) == (expected.x > 0.3) and (c.g > 0.5) == (expected.y > 0.3) and (c.b > 0.5) == (expected.z > 0.3):
					right += 1
				else:
					wrong += 1
		print("LIBERAFX ", sample, " ", view[0], " right ", right, " wrong ", wrong)
		if not require(right > 1000 and wrong == 0, "Surface Normal, %s: %d of %d pixels have another direction" % [view[0], wrong, right + wrong]):
			return false
	player.stop()
	owner.queue_free()
	await process_frame
	return true

# It plays, draws, changes with time and is gone when it stops.
func animates(viewport: SubViewport, output: String, sample: String) -> bool:
	var owner := Node3D.new()
	viewport.add_child(owner)
	var player: Variant = ClassDB.instantiate("LiberaFxEffect")
	owner.add_child(player)
	if not is_there(sample):
		return false
	if not require(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, "Cannot play " + sample + ": " + player.get_gpu_error()):
		return false
	player.set_process_internal(false)
	if not require(player._advance(0.1) == 0, "Cannot advance " + sample):
		return false
	var first: Image = await capture(viewport, sample)
	if not require(colored(first) > 20, sample + " produced no visible pixels"):
		return false
	first.save_png(output + "/" + sample + "-first.png")
	if not require(player._advance(0.5) == 0, "Cannot animate " + sample):
		return false
	var second: Image = await capture(viewport, sample)
	if not require(first.get_data() != second.get_data(), sample + " did not animate"):
		return false
	second.save_png(output + "/" + sample + "-animated.png")
	player.stop()
	var stopped: Image = await capture(viewport)
	if not require(colored(stopped) == 0, "Stopped procedural output remained visible"):
		return false
	owner.queue_free()
	await process_frame
	return true

# #391: Compatibility has no compute, which draws the textures that move, and an effect that needs one does not start.
# With a picture for its still textures, as an import makes them, an effect plays with its models and materials.
func compatibility(viewport: SubViewport, camera: Camera3D, output: String) -> void:
	for sample in ["Slash", "Shockwave", "Beam", "FixedModel", "ConnectedModel", "PointModels", "Tornado", "EnergyBall"]:
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		viewport.add_child(player)
		if not is_there(sample):
			return
		var bytes := FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")
		var still := give_pictures(player, bytes)
		var played: int = player._play_package(bytes)
		player.set_process_internal(false)
		player._advance(0.1)
		var drawn: Image = await capture(viewport, sample)
		print("OBS %s: %d still textures, play %d, %d pixels" % [sample, still, played, colored(drawn)])
		player.stop()
		player.queue_free()
		await process_frame
	for sample in ["Petals", "PointSetPetals", "Vine"]:
		if not await animates(viewport, output, sample):
			return
	for sample in ["SurfaceNormalBall", "SurfaceNormalBallCamera", "BentNormalBall", "BentNormalBallWorld"]:
		if not await has_surface_normal(viewport, camera, output, sample):
			return
	for sample in ["FresnelBall", "TexturesBall5", "TexturesBall12"]:
		if not await has_fresnel(viewport, camera, output, sample):
			return
	print("PASS: procedural models and materials in Compatibility")
	quit(0)

func give_pictures(player: Variant, bytes: PackedByteArray) -> int:
	var still: Array = ClassDB.class_call_static("LiberaTextureAssets", "constant_textures", bytes)
	for texture: Dictionary in still:
		player.set_texture_binding("procedural:%s:%s" % [texture["node"], texture["content"]],
			ImageTexture.create_from_image(ClassDB.class_call_static("LiberaTextureAssets", "bake", bytes, texture["node"])))
	return still.size()

func run() -> void:
	if not GDExtensionManager.is_extension_loaded("res://liberafx.gdextension"):
		if not require(GDExtensionManager.load_extension("res://liberafx.gdextension") == GDExtensionManager.LOAD_STATUS_OK, "Cannot load procedural extension"):
			return
	RenderingServer.set_default_clear_color(Color.BLACK)
	var output := "res://proof"
	if OS.get_cmdline_user_args().size() > 0:
		output = OS.get_cmdline_user_args()[0]
	DirAccess.make_dir_recursive_absolute(output)
	var viewport := SubViewport.new()
	viewport.size = Vector2i(320, 240)
	viewport.own_world_3d = true
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.position = Vector3(4, 3, 6)
	camera.look_at(Vector3(0, 0.8, 0))
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 5.0
	camera.current = true
	if RenderingServer.get_rendering_device() == null:
		await compatibility(viewport, camera, output)
		return
	# #192: a fixed and a connected model, particles on a model's points drawn as models, and a model with
	# branches (Merge, Copy to Points), also with the points of a Point Set.
	for sample in ["Slash", "Shockwave", "Beam", "FixedModel", "ConnectedModel", "PointModels", "Petals", "PointSetPetals", "Tornado", "Vine", "EnergyBall"]:
		if not await animates(viewport, output, sample):
			return
	# #192: a model on the points of a spline that the game adds after Play, drawn by the CPU and by the GPU: until then it
	# draws nothing and says so once, then it appears without a restart.
	var log := WarningLog.new()
	OS.add_logger(log)
	var told := 0
	for sample in ["SplinePetals", "GpuSplinePetals"]:
		var owner := Node3D.new()
		viewport.add_child(owner)
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		owner.add_child(player)
		if not is_there(sample):
			return
		if not require(player._play_package(FileAccess.get_file_as_bytes("res://" + sample + ".lfxp")) == 0, "Cannot play " + sample + ": " + player.get_gpu_error()):
			return
		player.set_process_internal(false)
		for i in range(5):
			if not require(player._advance(0.02) == 0, "Cannot advance " + sample + " without its spline"):
				return
		var waiting: Image = await capture(viewport)
		if not require(colored(waiting) == 0, sample + " drew something without points"):
			return
		told += 1
		if not require(log.count("draws nothing until the Point Set 'Places' has points.") == told, sample + " must say once why it draws nothing: " + str(log.lines)):
			return
		var path := Path3D.new()
		path.curve = Curve3D.new()
		for point in [Vector3(-1, 0, 0), Vector3(0, 0, 1), Vector3(1, 0, 0)]:
			path.curve.add_point(point)
		owner.add_child(path)
		for i in range(5):
			if not require(player._advance(0.02) == 0, "Cannot advance " + sample + " with its spline"):
				return
		var drawn: Image = await capture(viewport, sample)
		drawn.save_png(output + "/" + sample + ".png")
		if not require(colored(drawn) > 20, sample + " did not appear with its points"):
			return
		player.stop()
		owner.queue_free()
		await process_frame
	OS.remove_logger(log)
	for sample in ["SweepShapes", "SplineBeam"]:
		if not await has_core_vertices(viewport, output, sample):
			return
	# LineDistances (#405): a baked texture that compares its distances to lines with those of Core, in the same colours (Tests/LineDistanceFixture.cs).
	for sample in ["LineDistances", "TileCellsHexagons", "TileCellsBricks", "TileCellsTriangles", "TileCellsRhombuses", "TileCellsSphere", "PictureMathsNumbers"]:
		if not await has_core_tile_cells(viewport, output, sample):
			return
	for sample in ["SurfaceNormalBall", "SurfaceNormalBallCamera", "BentNormalBall", "BentNormalBallWorld"]:
		if not await has_surface_normal(viewport, camera, output, sample):
			return
	for sample in ["FresnelBall", "TexturesBall5", "TexturesBall12"]:
		if not await has_fresnel(viewport, camera, output, sample):
			return
	print("PASS: compiler-produced procedural samples; Vulkan compute, generated Model Draw, animation and stop disappearance")
	quit(0)
