@tool
extends Node
## Connects a local editor to a dedicated LiberaFxEffect.

signal connection_closed
signal frame_rejected(result: int)
signal preview_error(message: String)
signal package_preview_ready(sequence: int)
signal preview_signal_dispatched(node_id: String, sequence: int)

const MAX_PACKET_BYTES := 16 * 1024 * 1024
const OUTBOUND_BYTES := 2 * 1024 * 1024
const CONNECT_TIMEOUT_MS := 8000
const SCENE_FRAME := 5

var _peer: WebSocketPeer
var _player: Node
var _deadline: int
var _resync_pending := false
var _package_preview: RefCounted
var _resource_adapter: Script
var _pictures: Node
var _hello_sent := false
# #263: the last program the preview acknowledged and the last "statistics" message sent (once a second at most).
var _program_sequence := -1
var _last_statistics := ""
var _next_statistics_msec := 0


## Uses a dedicated, idle player with its asset bindings already configured.
func connect_package_local(player: Node, invitation: String, public_pem: String) -> Error:
	if not is_inside_tree() or not is_instance_valid(player) or not player.is_inside_tree():
		return ERR_INVALID_PARAMETER
	if not player.has_method("_play_package") or not player.has_method("_advance") \
				or not player.has_method("get_playback_generation") or not player.has_method("is_playing") \
				or not player.has_method("get_gpu_error") or not player.has_method("stop"):
		return ERR_UNAVAILABLE
	if player.call("is_playing"):
		return ERR_BUSY
	var package_script: Script = load(
			get_script().resource_path.get_base_dir().path_join("liberafx_package_preview.gd"))
	if package_script == null:
		return ERR_FILE_NOT_FOUND
	var info: Variant = JSON.parse_string(invitation)
	if not info is Dictionary or info.get("type") != "liberafx_preview_connection" or info.get("version") != 1:
		return ERR_INVALID_DATA
	var host: String = str(info.get("host", ""))
	var port_value: Variant = info.get("port")
	if host not in ["localhost", "127.0.0.1"] or typeof(port_value) not in [TYPE_INT, TYPE_FLOAT]:
		return ERR_INVALID_DATA
	var port: int = int(port_value)
	if port != port_value or port < 1 or port > 65535:
		return ERR_INVALID_DATA
	var token: String = str(info.get("accessToken", ""))
	var fingerprint: String = str(info.get("certificateFingerprint", "")).to_lower()
	if not _is_hex64(token) or not _is_hex64(fingerprint):
		return ERR_INVALID_DATA

	const START := "-----BEGIN CERTIFICATE-----"
	const END := "-----END CERTIFICATE-----"
	var normalized := public_pem.strip_edges()
	if normalized.length() > 8192 or not normalized.begins_with(START) or not normalized.ends_with(END):
		return ERR_INVALID_DATA
	var base64 := normalized.substr(START.length(), normalized.length() - START.length() - END.length())
	if base64.contains("-"):
		return ERR_INVALID_DATA
	var der := Marshalls.base64_to_raw(base64.replace("\r", "").replace("\n", ""))
	if der.is_empty():
		return ERR_INVALID_DATA
	var hash := HashingContext.new()
	if hash.start(HashingContext.HASH_SHA256) != OK or hash.update(der) != OK:
		return ERR_INVALID_DATA
	if hash.finish().hex_encode() != fingerprint:
		return ERR_UNAUTHORIZED
	var trust := X509Certificate.new()
	if trust.load_from_string(normalized) != OK:
		return ERR_INVALID_DATA

	var socket := WebSocketPeer.new()
	socket.inbound_buffer_size = MAX_PACKET_BYTES
	socket.max_queued_packets = 8
	socket.outbound_buffer_size = OUTBOUND_BYTES # a reply with pictures or a mesh is up to 1 MiB
	socket.handshake_headers = PackedStringArray(["X-LiberaFx-Preview-Token: " + token])
	# The editor listener is IPv4; localhost may resolve to ::1 first.
	var url := "wss://127.0.0.1:%d/preview?protocol=3" % port
	url += "&godotPackagePreview=1"
	var result := socket.connect_to_url(url,
			TLSOptions.client(trust, "localhost"))
	if result != OK:
		return result
	disconnect_preview()
	_player = player
	_package_preview = package_script.new()
	_package_preview.call("initialize", player)
	var adapter_path: String = (get_script() as Script).resource_path.get_base_dir().path_join("liberafx_resource_adapter.gd")
	if ResourceLoader.exists(adapter_path):
		_resource_adapter = load(adapter_path) as Script
	var pictures_path := adapter_path.get_base_dir().path_join("liberafx_preview_pictures.gd")
	if ResourceLoader.exists(pictures_path):
		_pictures = (load(pictures_path) as Script).new()
		add_child(_pictures)
	_peer = socket
	_deadline = Time.get_ticks_msec() + CONNECT_TIMEOUT_MS
	_hello_sent = false
	set_process(true)
	return OK


func disconnect_preview() -> void:
	if _peer != null:
		_peer.close()
		_peer = null
	if _package_preview != null:
		_package_preview.call("close")
		_package_preview = null
	if _pictures != null:
		_pictures.queue_free()
		_pictures = null
	_player = null
	_resync_pending = false
	_hello_sent = false
	_program_sequence = -1
	_last_statistics = ""
	set_process(false)


func _process(_delta: float) -> void:
	if _peer == null:
		return
	_peer.poll()
	var state := _peer.get_ready_state()
	if not is_instance_valid(_player) or state == WebSocketPeer.STATE_CLOSED or (
			state == WebSocketPeer.STATE_CONNECTING and Time.get_ticks_msec() > _deadline):
		disconnect_preview()
		connection_closed.emit()
		return
	if state != WebSocketPeer.STATE_OPEN:
		return
	if _package_preview != null and not _hello_sent:
		var caps := ["godotPackagePreview", "statistics"]
		if _resource_adapter != null:
			caps.append("assets")
			caps.append("resourceIdentity")
			if Engine.is_editor_hint():
				caps.append("assetImport")
		if _pictures != null:
			caps.append("previewPictures")
			caps.append("previewPictureSequence")
		var hello := {"type": "hello", "engine": "Godot", "role": "editor", "version": 1, "capabilities": caps}
		# #450: where written pictures belong; the editor leaves a folder longer than this out.
		var project := ProjectSettings.globalize_path("res://").trim_suffix("/")
		if project.length() <= 512:
			hello["projectFolder"] = project
		if _peer.send_text(JSON.stringify(hello)) != OK:
			disconnect_preview()
			connection_closed.emit()
			return
		_hello_sent = true
	for _packet in range(8):
		if _peer.get_available_packet_count() == 0:
			break
		var bytes := _peer.get_packet()
		var request := _request_text(bytes, _peer.was_string_packet())
		if not request.is_empty():
			if not _answer(request):
				disconnect_preview()
				connection_closed.emit()
				return
			continue
		if _peer.was_string_packet():
			disconnect_preview()
			frame_rejected.emit(ERR_INVALID_DATA)
			return
		if bytes.size() > MAX_PACKET_BYTES:
			disconnect_preview()
			frame_rejected.emit(ERR_INVALID_DATA)
			return
		if _package_preview != null:
			var outcome: Dictionary = _package_preview.call("consume", bytes)
			if outcome.has("diagnostic"):
				preview_error.emit(str(outcome["diagnostic"]))
			var package_result: int = int(outcome["result"])
			if package_result != 0:
				preview_error.emit(str(_package_preview.get("error")))
				if bytes.size() >= 16 and bytes.decode_u16(6) == 1: # a program that stops in its first step
					_send_statistics(bytes.decode_u64(8))
				frame_rejected.emit(package_result)
				return
			for signal_request in outcome.get("signals", []):
				preview_signal_dispatched.emit(
						str(signal_request["nodeId"]), int(signal_request["sequence"]))
			if outcome["resync"]:
				if not _resync_pending:
					if _peer.send_text('{"type":"resync"}') != OK:
						disconnect_preview()
						connection_closed.emit()
						return
					_resync_pending = true
			elif outcome.get("snapshot", false):
				_resync_pending = false
				var ack := JSON.stringify({"type": "package_preview_ack",
						"programSequence": outcome["sequence"]})
				if _peer.send_text(ack) != OK:
					disconnect_preview()
					connection_closed.emit()
					return
				_program_sequence = int(outcome["sequence"])
				package_preview_ready.emit(int(outcome["sequence"]))
			continue
	if _package_preview != null:
		var tick_result: int = int(_package_preview.call("tick"))
		if tick_result != 0:
			preview_error.emit(str(_package_preview.get("error")))
			_send_statistics(_program_sequence) # #445: the node it stopped at
			frame_rejected.emit(tick_result)
			return
		_send_statistics()


# A request of the editor (assets, resource identity, pictures) comes in a Scene frame with sequence 0, as to every
# engine; a parameter delta is a Scene frame too, but has the sequence of its program. "" when it is not a request.
func _request_text(bytes: PackedByteArray, is_text: bool) -> String:
	if is_text:
		return bytes.get_string_from_utf8()
	const HEADER := 48
	if bytes.size() <= HEADER or bytes.size() > MAX_PACKET_BYTES or bytes.slice(0, 4).get_string_from_ascii() != "LFXP" \
			or bytes.decode_u16(4) != 1 or bytes.decode_u16(6) != SCENE_FRAME or bytes.decode_u64(8) != 0:
		return ""
	return bytes.slice(HEADER).get_string_from_utf8()


# False when the connection is broken.
func _answer(text: String) -> bool:
	var request: Variant = JSON.parse_string(text)
	if request is Dictionary and request.get("type") == "preview_pictures" and _pictures != null and _package_preview != null:
		_send_pictures(request)
		return true
	if request is Dictionary and request.get("type") == "preview_pictures_cancel" and _pictures != null:
		_pictures.call("cancel", str(request.get("requestId", "")))
		return true
	if _resource_adapter == null:
		return false
	var reply := str(_resource_adapter.call("process_request", text))
	return reply.is_empty() or _peer.send_text(reply) == OK


# Takes several frames; the preview goes on meanwhile. A reply for a connection that has gone is dropped.
func _send_pictures(request: Dictionary) -> void:
	var peer := _peer
	if request.has("format"):
		await _pictures.call("stream", request, _package_preview, _send_part.bind(peer))
		return
	var reply: String = await _pictures.call("reply", request, _package_preview, _program_sequence)
	if peer == _peer and peer != null and peer.send_text(reply) != OK:
		preview_error.emit("The preview pictures could not be sent.")


# One message of a sequence of pictures (#400). Waits until the connection has room for it; false when it has gone.
func _send_part(text: String, peer: WebSocketPeer) -> bool:
	while peer == _peer and peer != null and peer.get_current_outbound_buffered_amount() + text.length() > OUTBOUND_BYTES - 65536:
		await get_tree().process_frame
	return peer == _peer and peer != null and peer.send_text(text) == OK


# #263: the previewed effect's counters, when they changed (once a second at most). Nothing is sent until a counter
# is nonzero; afterwards every change, a return to zero included (a new program starts a new host).
# failed: the program that has just stopped with an error; its message does not wait.
func _send_statistics(failed := -1) -> void:
	var sequence := _program_sequence if failed < 0 else failed
	if sequence < 0 or (failed < 0 and Time.get_ticks_msec() < _next_statistics_msec):
		return
	_next_statistics_msec = Time.get_ticks_msec() + 1000
	var message := str(_package_preview.call("statistics_message", sequence))
	if message.is_empty() or message == _last_statistics or (failed >= 0 and not message.contains("\"failure\":")):
		return
	if _last_statistics.is_empty() and message.contains("\"counters\":{}") and not message.contains("\"boxes\":") \
			and not message.contains("\"effects\":"):
		return
	if _peer.send_text(message) == OK:
		_last_statistics = message


func _exit_tree() -> void:
	disconnect_preview()


func _is_hex64(text: String) -> bool:
	if text.length() != 64:
		return false
	for character in text:
		if character.to_lower() not in "0123456789abcdef":
			return false
	return true
