@tool
extends Node
## Connects the LIBERA FX editor on this PC to a dedicated LiberaFxEffect. Finding and checking the editor, the order of its
## messages and connecting again are Core's live preview library (LiberaPreviewConnection, #574); the WebSocket and the player are here.

signal connection_closed
signal frame_rejected(result: int)
signal preview_error(message: String)
signal package_preview_ready(sequence: int)
signal preview_signal_dispatched(node_id: String, sequence: int)

const PackagePreview := preload("liberafx_package_preview.gd")
const ResourceAdapter := preload("liberafx_resource_adapter.gd")
const PreviewPictures := preload("liberafx_preview_pictures.gd")
const OUTBOUND_BYTES := 2 * 1024 * 1024
const BUSY := 5 # LIBERA_BUSY
## As in liberafx/LivePreview.h.
enum State { DISCONNECTED, SEARCHING, CHOOSE, CONNECTING, CONNECTED, RECONNECTING }
const PROBLEMS: Array[String] = ["Disconnected.",
		"No LIBERA FX found. Start LIBERA FX on this PC, then Connect, or use Advanced ▸ Paste Connection.",
		"Too many LIBERA FX editors. Use Advanced ▸ Paste Connection.",
		"Local discovery is available on Windows. Use Advanced ▸ Paste Connection.",
		"Invalid local discovery pipe override.",
		"The invitation is not valid. Copy it again in LIBERA FX > Preview Connections.",
		"The invitation is for another computer.",
		"The certificate is not the one of the invited editor.",
		"Could not connect to LIBERA FX.",
		"Connection closed.",
		"LIBERA FX sent something this version does not know. Use matching builds."]

var _connection: RefCounted
var _player: Node
var _package_preview: PackagePreview
var _pictures: Node
var _socket: WebSocketPeer
var _socket_id := 0
var _socket_open := false
var _unread: Variant = null # a message the library had no room for yet
var _new_package := false
var _signals_sent := 0
var _last_failure := ""


## Uses a dedicated, idle player with its asset bindings already configured.
func connect_package_local(player: Node, invitation: String, public_pem: String) -> Error:
	var usable := _check_player(player)
	if usable != OK:
		return usable
	if not _setup():
		return ERR_UNAVAILABLE
	if _connection.connect_invitation(invitation, public_pem) != 0:
		return ERR_UNAUTHORIZED if _connection.get_problem() == 7 else ERR_INVALID_DATA
	_begin(player)
	return OK


## Finds the LIBERA FX editor of this PC and connects; with several, get_found_editors and select_editor. test_pipe is for tests.
func find_editor(player: Node, test_pipe := "") -> Error:
	var usable := _check_player(player)
	if usable != OK:
		return usable
	if not _setup():
		return ERR_UNAVAILABLE
	if _connection.find_editor(test_pipe) != 0:
		return FAILED
	_begin(player)
	return OK


func get_found_editors() -> Array:
	return _connection.get_found_editors() if _connection != null else []


func select_editor(pipe: String) -> bool:
	return _connection != null and _connection.select_editor(pipe) == 0


func get_state() -> State:
	return _connection.get_state() if _connection != null else State.DISCONNECTED


func status_text() -> String:
	match get_state():
		State.SEARCHING:
			return "Finding LIBERA FX on this PC..."
		State.CHOOSE:
			return "Several LIBERA FX editors found. Pick one."
		State.CONNECTING:
			return "Connecting to LIBERA FX..."
		State.CONNECTED:
			var sequence: int = _connection.get_program_sequence()
			return "Connected: previewing package #%d." % sequence if sequence > 0 else "Connected to LIBERA FX."
		State.RECONNECTING:
			return "Connection lost. Connecting again (%d of %d)..." % [_connection.get_attempt(), _connection.get_attempt_count()]
	if _connection != null:
		return PROBLEMS[_connection.get_problem()]
	return PROBLEMS[0] if ClassDB.class_exists(&"LiberaPreviewConnection") else "This build has no live preview."


func disconnect_preview() -> void:
	if _connection != null:
		_connection.disconnect_editor()
	_end()


func _check_player(player: Node) -> Error:
	if not is_inside_tree() or not is_instance_valid(player) or not player.is_inside_tree():
		return ERR_INVALID_PARAMETER
	if not player.has_method("_play_package") or not player.has_method("get_playback_generation"):
		return ERR_UNAVAILABLE
	return ERR_BUSY if player.call("is_playing") else OK


func _setup() -> bool:
	if _connection != null:
		return true
	if not ClassDB.class_exists(&"LiberaPreviewConnection"):
		return false
	var connection: RefCounted = ClassDB.instantiate(&"LiberaPreviewConnection")
	if not connection.setup(self, PackedStringArray(["statistics", "assets", "resourceIdentity", "previewPictures", "previewPictureSequence"]),
			ClassDB.class_call_static(&"LiberaFxEffect", &"_renderer_id")):
		return false
	_connection = connection
	return true


func _begin(player: Node) -> void:
	_end()
	_player = player
	_package_preview = PackagePreview.new()
	_package_preview.initialize(player)
	_pictures = PreviewPictures.new()
	add_child(_pictures)
	set_process(true)


func _end() -> void:
	if _package_preview != null:
		_package_preview.close()
		_package_preview = null
	if _pictures != null:
		_pictures.queue_free()
		_pictures = null
	_player = null
	_new_package = false
	_signals_sent = 0
	_last_failure = ""
	set_process(false)


func _process(delta: float) -> void:
	if _package_preview == null:
		return
	if not is_instance_valid(_player):
		disconnect_preview()
		connection_closed.emit()
		return
	_poll_socket()
	_connection.tick(delta)
	if _package_preview == null: # a handler of a signal disconnected
		return
	if get_state() == State.DISCONNECTED:
		if _connection.get_problem() == 10:
			frame_rejected.emit(ERR_INVALID_DATA)
		_end()
		connection_closed.emit()
		return
	if _new_package: # the library has told the editor
		_new_package = false
		package_preview_ready.emit(_connection.get_program_sequence())
		if _package_preview == null:
			return
	var result := _package_preview.tick()
	if result == 0:
		_last_failure = ""
	elif _package_preview.error != _last_failure:
		_last_failure = _package_preview.error
		_connection.effect_stopped() # #445: the editor shows the node it stopped at
		preview_error.emit(_last_failure)
		frame_rejected.emit(result)


# ---- The socket ----

func _poll_socket() -> void:
	if _socket == null:
		return
	_socket.poll()
	var state := _socket.get_ready_state()
	if state == WebSocketPeer.STATE_OPEN and not _socket_open:
		_socket_open = true
		_connection.socket_opened(_socket_id)
	while _unread != null or _socket.get_available_packet_count() > 0:
		if _unread == null:
			var bytes := _socket.get_packet()
			_unread = [bytes, _socket.was_string_packet()]
		if _connection.socket_received(_socket_id, _unread[0], _unread[1]) == BUSY:
			return
		_unread = null
		# A large package comes in many messages, and the socket holds only a few.
		if _socket.get_available_packet_count() == 0:
			_socket.poll()
			state = _socket.get_ready_state()
	if state == WebSocketPeer.STATE_CLOSED:
		_connection.socket_closed(_socket_id)


# certificate is the only one that is trusted: another editor, or anybody else on this port, gets no request and no token.
func _on_socket_open(id: int, url: String, certificate: String, token: String) -> bool:
	var trust := X509Certificate.new()
	if trust.load_from_string(certificate.strip_edges()) != OK:
		return false
	var socket := WebSocketPeer.new()
	# The socket takes this memory now, and twice as much for its ring, which keeps one byte free.
	socket.inbound_buffer_size = _connection.get_maximum_message() + 1
	socket.max_queued_packets = 8
	socket.outbound_buffer_size = OUTBOUND_BYTES # a reply with pictures or a mesh is up to 1 MiB
	socket.handshake_headers = PackedStringArray(["X-LiberaFx-Preview-Token: " + token])
	if socket.connect_to_url(url, TLSOptions.client(trust, "localhost")) != OK:
		return false
	_socket = socket
	_socket_id = id
	_socket_open = false
	_unread = null
	return true


func _on_socket_send(id: int, text: String) -> bool:
	return _socket != null and id == _socket_id and _socket.send_text(text) == OK


func _on_socket_close(id: int) -> void:
	if _socket != null and id == _socket_id:
		_socket.close()
		_socket = null
		_unread = null


# ---- What the editor sends ----

func _on_package(package: PackedByteArray, time: float) -> String:
	var problem := _package_preview.accept_package(package, time)
	_signals_sent = 0
	_last_failure = problem
	_new_package = problem.is_empty()
	if not _new_package:
		preview_error.emit(problem)
		frame_rejected.emit(ERR_INVALID_DATA)
	return problem


func _on_time(time: float) -> void:
	_package_preview.set_time(time)


func _on_parameters(json: PackedByteArray) -> bool:
	return _package_preview.apply_parameters(json)


func _on_instances(matrices: PackedFloat64Array) -> void:
	_report(_package_preview.set_instances(matrices))


func _on_quality(tier: int) -> void:
	_package_preview.set_quality(tier)


func _on_lod_distance(metres: float) -> void:
	_package_preview.set_lod_distance(metres)


func _on_signals(nodes: PackedStringArray, time: float) -> void:
	var problem := _package_preview.send_signals(nodes, time)
	_report(problem)
	if problem.is_empty():
		for node in nodes:
			_signals_sent += 1
			preview_signal_dispatched.emit(node, _signals_sent)


func _on_compile_error(text: String) -> void:
	_package_preview.error = text
	preview_error.emit(text)


func _on_reset() -> void:
	_package_preview.reset()


# Before _end, which every way out calls: gives the game's settings back at once.
func _on_ended() -> void:
	if _package_preview != null:
		_package_preview.close()


func _on_statistics() -> Dictionary:
	return _package_preview.statistics()


func _report(problem: String) -> void:
	if not problem.is_empty():
		preview_error.emit(problem)


# ---- The editor's questions: pictures of the effect, and the project's assets ----

func _on_request(text: String) -> void:
	var request: Variant = JSON.parse_string(text)
	var type: Variant = request.get("type") if request is Dictionary else null
	if type == "preview_pictures":
		_send_pictures(request)
	elif type == "preview_pictures_cancel":
		_pictures.call("cancel", str(request.get("requestId", "")))
	else:
		var reply := str(ResourceAdapter.process_request(text))
		if not reply.is_empty():
			_connection.send(reply)


# Takes several frames; the preview goes on meanwhile. A reply for a connection that has gone is dropped.
func _send_pictures(request: Dictionary) -> void:
	var id := _socket_id
	if request.has("format"):
		await _pictures.call("stream", request, _package_preview, _send_part.bind(id))
		return
	var reply: String = await _pictures.call("reply", request, _package_preview, _connection.get_program_sequence())
	if _is_current(id) and _connection.send(reply) != 0:
		preview_error.emit("The preview pictures could not be sent.")


# One message of a sequence of pictures (#400). Waits until the connection has room for it; false when it has gone.
func _send_part(text: String, id: int) -> bool:
	while _is_current(id) and _socket.get_current_outbound_buffered_amount() + text.length() > OUTBOUND_BYTES - 65536:
		await get_tree().process_frame
	return _is_current(id) and _connection.send(text) == 0


func _is_current(id: int) -> bool:
	return _socket != null and id == _socket_id


func _exit_tree() -> void:
	disconnect_preview()
