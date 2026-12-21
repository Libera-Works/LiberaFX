extends SceneTree
## #139 Live Game on Godot: the isolated spool endpoint (Core's protocol) creates a real playback from transferred
## bytes, failed or unsupported replacements keep it, destroy and replays are handled.


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var package := FileAccess.get_file_as_bytes("res://cpu-particles.lfxp")
	if not check(not package.is_empty(), "CPU particle fixture is available"):
		return
	var spool := OS.get_user_data_dir().path_join("live-game-smoke")
	DirAccess.make_dir_recursive_absolute(spool)

	var endpoint: Variant = ClassDB.instantiate("LiberaLiveGameEndpoint")
	if not check(endpoint != null, "Endpoint class is registered"):
		return
	endpoint.isolated_session_root = spool
	root.add_child(endpoint)
	if not check(not endpoint.start_endpoint(), "No opt-in, no endpoint"):
		return
	endpoint.development_opt_in = true
	if not check(endpoint.start_endpoint(), "Endpoint starts: " + endpoint.get_last_error()):
		return
	var directory: String = endpoint.get_endpoint_directory()
	var descriptor: Variant = JSON.parse_string(FileAccess.get_file_as_string(directory.path_join("endpoint.json")))
	if not check(descriptor is Dictionary and descriptor.get("engine") == "Godot" and
			descriptor.get("protocol") == 1.0 and directory.get_file().begins_with("godot-"),
			"Endpoint descriptor names Godot: " + str(descriptor)):
		return
	var session: String = descriptor["session"]

	var sequence := [0]
	var send := func(operation: String, target: String, bytes: PackedByteArray, sequence_text := "") -> Dictionary:
		sequence[0] += 1
		var command := {
			"protocol": 1, "session": session, "operation": operation, "target": target,
			"sequence": sequence_text if not sequence_text.is_empty() else str(sequence[0]),
			"packageBase64": Marshalls.raw_to_base64(bytes) if not bytes.is_empty() else "", "label": "Live smoke", "policy": "restart",
			"debugOwner": "",
		}
		var file := FileAccess.open(directory.path_join("request.json"), FileAccess.WRITE)
		file.store_string(JSON.stringify(command))
		file.close()
		endpoint.pump_endpoint()
		endpoint.pump_endpoint()
		var response: Variant = JSON.parse_string(FileAccess.get_file_as_string(directory.path_join("response.json")))
		return response if response is Dictionary else {}

	var created: Dictionary = send.call("create", "", package)
	if not check(created.get("result") == "Ok" and not str(created.get("target", "")).is_empty(),
			"Transferred package creates a playback: " + str(created)):
		return
	var target: String = created["target"]
	var listed: Array = endpoint.list_instances()
	if not check(listed.size() == 1 and listed[0]["target"] == target and listed[0]["player"] != null and
			listed[0]["player"].is_playing(), "The live playback is a real playing LiberaEffectPlayer"):
		return
	var original: Object = listed[0]["player"]

	var broken: Dictionary = send.call("replace", target, PackedByteArray([1, 2, 3]))
	if not check(broken.get("result") != "Ok" and endpoint.list_instances()[0]["player"] == original,
			"A malformed replacement keeps the playing instance: " + str(broken)):
		return
	# CPU particles are not a restartable root-render package: Core refuses the swap and the playback stays.
	var refused: Dictionary = send.call("replace", target, package)
	if not check(refused.get("result") == "UnsupportedBinary" and endpoint.list_instances()[0]["player"] == original,
			"An unsupported replacement keeps the playing instance: " + str(refused)):
		return
	var second: Dictionary = send.call("create", "", package)
	if not check(second.get("result") == "Ok" and second["target"] != target and endpoint.list_instances().size() == 2,
			"A second transfer makes a second playback: " + str(second)):
		return
	var replayed: Dictionary = send.call("list", "", PackedByteArray(), "1")
	if not check(replayed.get("result") == "InvalidHandle", "A replayed sequence is refused: " + str(replayed)):
		return
	var destroyed: Dictionary = send.call("destroy", target, PackedByteArray())
	if not check(destroyed.get("result") == "Ok" and endpoint.list_instances().size() == 1 and
			endpoint.list_instances()[0]["target"] == second["target"],
			"Destroy ends the playback: " + str(destroyed)):
		return

	endpoint.stop_endpoint()
	if not check(not FileAccess.file_exists(directory.path_join("endpoint.json")),
			"Stopping removes the descriptor"):
		return
	print("LIVE GAME SMOKE PASS")
	quit(0)


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
