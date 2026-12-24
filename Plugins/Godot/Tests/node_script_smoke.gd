extends SceneTree

# #508: a script on a LiberaFxEffect node has _ready, _process, _enter_tree and _exit_tree of its own, and the effect plays
# as without a script: it starts by itself, its time goes on, it stays with a change of parent and stops when the node is out
# of the tree. The same for the script that extends another one and calls super. LiberaPointSource and LiberaFieldReceiver
# work on with a script too. RootGameIo.lfxp: a CPU package that plays until it is stopped.

const PackageScript := preload("res://liberafx_package.gd")

var failures := 0


class Plain extends LiberaFxEffect:
	var calls := {}

	func count(name: String) -> void:
		calls[name] = calls.get(name, 0) + 1

	func _enter_tree() -> void:
		count("enter")

	func _ready() -> void:
		count("ready")

	func _process(_delta: float) -> void:
		count("process")

	func _exit_tree() -> void:
		count("exit")


class WithSuper extends Plain:
	func _enter_tree() -> void:
		super()

	func _ready() -> void:
		super()

	func _process(delta: float) -> void:
		super(delta)

	func _exit_tree() -> void:
		super()


class Points extends LiberaPointSource:
	func _process(_delta: float) -> void:
		pass


class Receiver extends LiberaFieldReceiver:
	func _physics_process(_delta: float) -> void:
		pass


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	for effect: LiberaFxEffect in [Plain.new(), WithSuper.new()]:
		await plays("extends a script" if effect is WithSuper else "a script", effect)
	await other_nodes()
	if failures == 0:
		print("PASS: a script on a LIBERA FX node does not take the place of the node's own work")
	quit(1 if failures > 0 else 0)


func plays(what: String, effect: LiberaFxEffect) -> void:
	var package: Resource = PackageScript.new()
	package.package_bytes = FileAccess.get_file_as_bytes("res://RootGameIo.lfxp")
	effect.package = package
	var first := Node3D.new()
	var second := Node3D.new()
	root.add_child(first)
	root.add_child(second)
	first.add_child(effect)
	check(effect.get_state() == LiberaFxEffect.STATE_PLAYING, what + ": Autoplay starts the effect")
	effect.play() # goes on with the rest where Autoplay failed
	await frames(4)
	var time := effect.get_effect_time()
	check(time > 0.0, "%s: the effect time goes on: %f" % [what, time])
	check(effect.calls.get("ready") == 1 and effect.calls.get("enter") == 1 and effect.calls.get("process", 0) >= 3,
		"%s: its own functions are called: %s" % [what, effect.calls])

	effect.reparent(second)
	await frames(3)
	check(effect.get_state() == LiberaFxEffect.STATE_PLAYING and effect.get_effect_time() > time, what + ": another parent, and it plays on")

	effect.set_process(false)
	time = effect.get_effect_time()
	await frames(3)
	check(effect.get_effect_time() > time, what + ": switching off the script's _process does not hold the effect")
	effect.set_process(true)

	effect.paused = true
	time = effect.get_effect_time()
	var calls: int = effect.calls["process"]
	await frames(3)
	check(effect.get_effect_time() == time and effect.calls["process"] >= calls + 2, what + ": paused, and the script's _process goes on")
	effect.paused = false

	effect.stop()
	calls = effect.calls["process"]
	await frames(3)
	check(effect.calls["process"] >= calls + 2, what + ": the script's _process goes on when nothing plays")

	effect.play()
	await frames(2)
	second.remove_child(effect)
	await frames(3)
	check(effect.get_state() == LiberaFxEffect.STATE_IDLE, "%s: out of the tree it stops: %d" % [what, effect.get_state()])
	effect.free()
	first.free()
	second.free()


func other_nodes() -> void:
	var points := Points.new()
	points.shared_name = "Scripted"
	points.local_points = PackedVector3Array([Vector3.ZERO, Vector3.ONE])
	root.add_child(points)
	var receiver := Receiver.new()
	root.add_child(receiver)
	await frames(4)
	await physics_frame
	await physics_frame
	var stats: Dictionary = points.get_shared_point_stats("Scripted")
	check(stats.get("points", 0) == 2, "a scripted LiberaPointSource publishes its points: %s" % [stats])
	check(receiver.get_last_sample().has("influence"), "a scripted LiberaFieldReceiver samples")
	points.free()
	receiver.free()


func frames(count: int) -> void:
	for index in count:
		await process_frame


func check(condition: bool, what: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + what)
	return condition
