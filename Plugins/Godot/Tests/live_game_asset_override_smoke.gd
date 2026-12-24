extends SceneTree
## #141 Tune while playing on Godot: through the real Live Game endpoint, a transfer refused for a missing engine
## asset changes nothing; an accepted one leaves the running effect alone and the next effect from the same asset
## plays the transferred package; a revoke restores the asset's own package for effects created afterwards.
## Fixtures: the Live Game compiler fixtures (Live.before / Live.after: the same graph, position x 1 -> 3).

const CUBE := "/Engine/BasicShapes/Cube.Cube"
# The identity both packages carry (the editor writes it on the first save; here it is stamped on the fixtures).
const ASSET := "141a0e01-0000-4000-8000-000000000141"


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	const EXTENSION = "res://liberafx.gdextension"
	if not GDExtensionManager.is_extension_loaded(EXTENSION):
		if not check(GDExtensionManager.load_extension(EXTENSION) == GDExtensionManager.LOAD_STATUS_OK,
				"Extension library loaded"):
			return
	var identities: Variant = JSON.parse_string(FileAccess.get_file_as_string("res://Live.identities.json"))
	if not check(identities is Dictionary, "Live Game fixture identities are available"):
		return
	var position_node: String = identities["position"]
	var own := stamp(FileAccess.get_file_as_bytes("res://Live.before.lfxp"))
	var transferred := stamp(FileAccess.get_file_as_bytes("res://Live.after.lfxp"))
	if not check(not own.is_empty() and not transferred.is_empty(), "Live Game fixtures carry the asset identity"):
		return

	var spool := OS.get_user_data_dir().path_join("live-game-asset-override-smoke")
	DirAccess.make_dir_recursive_absolute(spool)
	var endpoint: Variant = ClassDB.instantiate("LiberaLiveGameEndpoint")
	endpoint.isolated_session_root = spool
	endpoint.development_opt_in = true
	root.add_child(endpoint)
	endpoint.set_process(false) # pumped by hand below
	if not check(endpoint.start_endpoint(), "Endpoint starts: " + endpoint.get_last_error()):
		return
	var directory: String = endpoint.get_endpoint_directory()
	var descriptor: Variant = JSON.parse_string(FileAccess.get_file_as_string(directory.path_join("endpoint.json")))
	if not check(descriptor is Dictionary and descriptor.get("assetOverride") == "asset-override-v1",
			"The endpoint offers asset transfers: " + str(descriptor)):
		return
	var sequence := [0]
	var send := func(operation: String, bytes: PackedByteArray, asset := "") -> Dictionary:
		sequence[0] += 1
		var command := {
			"protocol": 1, "session": descriptor["session"], "operation": operation, "sequence": str(sequence[0]),
			"label": "Live.after",
		}
		if not bytes.is_empty():
			command["packageBase64"] = Marshalls.raw_to_base64(bytes)
		if not asset.is_empty():
			command["asset"] = asset
		var file := FileAccess.open(directory.path_join("request.json"), FileAccess.WRITE)
		file.store_string(JSON.stringify(command))
		file.close()
		endpoint.pump_endpoint()
		endpoint.pump_endpoint()
		var response: Variant = JSON.parse_string(FileAccess.get_file_as_string(directory.path_join("response.json")))
		if response is Dictionary and response.get("sequence") == str(sequence[0]):
			return response
		return {}

	# Nothing in the game binds the cube yet: the game refuses the transfer and names the asset; nothing changes.
	var refused: Dictionary = send.call("asset-override", transferred)
	if not check(refused.get("result") == "NodeNotFound" and CUBE in str(refused.get("error", "")) and
			(refused.get("overrides", [null]) as Array).is_empty(),
			"A transfer naming a missing engine asset is refused: " + str(refused)):
		return

	# Game code: an effect from the asset (unchanged by #141).
	var spawn := func(name: String) -> Object:
		var player: Variant = ClassDB.instantiate("LiberaFxEffect")
		player.name = name
		root.add_child(player)
		player.set_process_internal(false)
		player.set_mesh_binding(CUBE, BoxMesh.new())
		if player._play_package(own) != 0 or player._advance(0.1) != 0:
			return null
		return player
	var x := func(player: Object) -> float:
		var value: PackedFloat64Array = player._read_value(position_node)
		return value[3] if value.size() == 4 else NAN # row 0 of the Draw Matrix: its translation is component 3
	var drawn := func(player: Object) -> bool:
		player._advance(0.1)
		return int(player.get_render_stats().get("cpu_multimesh_batches", 0)) == 1

	var describe := func(player: Object) -> String:
		if player == null:
			return "did not play"
		return "override %s, x %s, stats %s" % [player.is_playing_asset_override(), x.call(player), player.get_render_stats()]

	var first: Object = spawn.call("BeforeTransfer")
	if not check(first != null and x.call(first) == 1.0 and drawn.call(first) and
			not first.is_playing_asset_override(), "The effect before the transfer plays the asset's own package"):
		return

	# The editor's Transfer: the game now binds the cube, so it accepts.
	var accepted: Dictionary = send.call("asset-override", transferred)
	if not check(accepted.get("result") == "Ok" and accepted.get("asset") == ASSET and
			(accepted.get("overrides", []) as Array).size() == 1, "The transfer is accepted: " + str(accepted)):
		return
	if not check(x.call(first) == 1.0 and drawn.call(first) and not first.is_playing_asset_override(),
			"The running effect keeps its package and its draw"):
		return
	var second: Object = spawn.call("AfterTransfer")
	if not check(second != null and second.is_playing_asset_override() and x.call(second) == 3.0 and
			drawn.call(second), "The next effect from the asset plays the transferred package: %s" % describe.call(second)):
		return
	# The debug-build marker: one node under the root (added deferred), its line shown while overrides are in force.
	await process_frame
	var marker: Node = root.get_node_or_null("__LiberaFxAssetOverrideMarker")
	var marker_label := func() -> Label:
		return marker.get_child(0).get_child(0) as Label if marker != null and marker.get_child_count() == 1 else null
	await process_frame
	if not check(marker_label.call() != null and marker_label.call().visible and
			"1 transferred asset override" in marker_label.call().text, "The override-active marker shows"):
		return

	# A transfer without an asset identity is refused and the accepted override stays.
	var anonymous: Dictionary = send.call("asset-override", FileAccess.get_file_as_bytes("res://Live.after.lfxp"))
	if not check(anonymous.get("result") != "Ok" and (anonymous.get("overrides", []) as Array).size() == 1,
			"A refused transfer leaves the override: " + str(anonymous)):
		return

	# Revoke: the next effect plays the asset's own package; the transferred one keeps running.
	var revoked: Dictionary = send.call("asset-revoke", PackedByteArray(), ASSET)
	if not check(revoked.get("result") == "Ok" and (revoked.get("overrides", [null]) as Array).is_empty(),
			"The revoke is accepted: " + str(revoked)):
		return
	var third: Object = spawn.call("AfterRevoke")
	if not check(third != null and not third.is_playing_asset_override() and x.call(third) == 1.0 and
			drawn.call(third), "After the revoke the asset's own package plays"):
		return
	if not check(second.is_playing_asset_override() and x.call(second) == 3.0,
			"The revoke leaves the running transferred effect"):
		return
	await process_frame
	if not check(not marker_label.call().visible, "The marker hides once no override is in force"):
		return

	for player in [first, second, third]:
		player.stop()
		player.free()
	endpoint.stop_endpoint()
	print("LIVE GAME ASSET OVERRIDE SMOKE PASS")
	quit(0)


# A copy of the package carrying ASSET (Core's host::withAssetId): the identity follows the package, the header's
# size grows by 16 and flag bit 0 says it is there. The other header flags (e.g. the compiled cost weight) are kept.
func stamp(bytes: PackedByteArray) -> PackedByteArray:
	if bytes.size() < 24 or (bytes.decode_u32(20) & 1) != 0:
		return PackedByteArray()
	var out := bytes.duplicate()
	out.append_array(ASSET.replace("-", "").hex_decode())
	out.encode_u64(8, out.size())
	out.encode_u32(20, bytes.decode_u32(20) | 1)
	return out


func check(condition: bool, label: String) -> bool:
	if not condition:
		push_error(label)
		quit(1)
	return condition
