extends SceneTree

const GpuParticles := preload("res://gpu_particles.generated.gd")

# #168/#175 GPU per-particle sort (docs/design/particle-sort.md), as Unreal's Libera.Runtime.GpuParticleSort and
# Unity's GpuParticleSortVerification: every case of gpu-particle-sort.json (View depth, Distance, Oldest and Youngest
# first; dead slots, ties and a capacity that is not a power of two; #226 Cells and Buckets with their Core plan) goes
# through the production passes (Keys and Step, or Clear, Digits, Offsets, Bases and Scatter)
# on a local RenderingDevice, and the slots in draw order must equal the fixture's, which the CPU twin
# (LiberaFx.Converter.Gpu.GpuParticleSort) computed. Fixture: CommentImageSmokeTests --gpu-particle-sort-fixture PATH; copy
# gpu-particle-sort.json next to this script. Needs a real RenderingDevice and test hooks.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var fixture = JSON.parse_string(FileAccess.get_file_as_string("res://gpu-particle-sort.json"))
	if not check(fixture is Dictionary and fixture.has("cases"), "Fixture exists"):
		return
	var player = ClassDB.instantiate("LiberaFxEffect")
	root.add_child(player)
	var kept := int(player.call("_test_shader_cache").entries)
	for item in fixture["cases"]:
		var capacity: int = item["capacity"]
		var particles := PackedByteArray()
		particles.resize(capacity * GpuParticles.STRIDE)
		# A fixture particle: Position, Age, Velocity, Lifetime, Color, Size, Rotation, one free; alive is a list of its own, and a dead particle has a Lifetime of 0.
		for slot in capacity:
			var at := slot * GpuParticles.STRIDE
			var lane := slot * 16
			for spec in [["Position", 3], ["Age", 1], ["Velocity", 3], ["Lifetime", 1], ["Color", 4], ["Size", 2], ["Rotation", 1]]:
				for component in spec[1]:
					particles.encode_float(at + GpuParticles.OFFSETS[spec[0]] + component * 4, item["particles"][lane])
					lane += 1
			particles.encode_float(at + GpuParticles.OFFSETS["Lifetime"], 1.0 if int(item["alive"][slot]) != 0 else 0.0)
		var outputs := PackedFloat32Array(item["outputs"])
		var camera := PackedFloat32Array([item["camera"][0], item["camera"][1], item["camera"][2],
			item["camera"][4], item["camera"][5], item["camera"][6]])
		var info := PackedInt64Array([capacity, int(item["stride"]), int(item["positionSlot"]), int(item["mode"])])
		# #226 Cells / Buckets cases: the Core plan after the four numbers (the counting-sort kernels).
		if item.get("plan") is Array and item["plan"].size() == 528:
			for word in item["plan"]:
				info.append(int(word))
		var result: Dictionary = player.call("_test_gpu_particle_sort", particles, outputs, camera, info)
		if not check(result["result"] == 0, "Sort %s ran (%s)" % [item["name"], result["error"]]):
			return
		var expected := PackedInt64Array(item["expected"])
		print("OBS: ", item["name"], " capacity ", capacity, " first ", Array(result["order"]).slice(0, 8))
		if not check(result["order"] == expected, "Sort %s matches the CPU twin" % item["name"]):
			return
	# #385: every case had a local device of its own; their compiled shaders went with them.
	var after := int(player.call("_test_shader_cache").entries)
	if not check(after == kept, "No compiled shader of a device that is gone is kept (%d, %d before)" % [after, kept]):
		return
	print("PASS: Godot GPU particle sort orders every fixture case as the CPU twin")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		printerr("FAIL: ", label)
		quit(1)
	return condition
