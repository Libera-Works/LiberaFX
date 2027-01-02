extends "liberafx_live_preview.gd"
## The live preview without a socket: a test plays the editor. Everything else is real, Core's library included.

const ABC := "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" # the SHA-256 of "abc", which is all of this certificate
const PEM := "-----BEGIN CERTIFICATE-----\nYWJj\n-----END CERTIFICATE-----\n"

var sent: Array[String] = []       # by the library, since the last feed
var problems: Array[String] = []   # preview_error, since the last feed
var stands_in := false             # takes any package and plays none


## A connected preview of this player, a child of the tree's root. The hello is in `sent`.
static func start(player: Node) -> Node:
	var link: Node = load("res://liberafx_test_preview_link.gd").new()
	player.get_tree().root.add_child(link)
	link.preview_error.connect(func(message: String) -> void: link.problems.append(message))
	var invitation := {"type": "liberafx_preview_connection", "version": 1, "host": "localhost", "port": 8766,
			"accessToken": "0123456789abcdef".repeat(4), "certificateFingerprint": ABC}
	var result: Error = link.connect_package_local(player, JSON.stringify(invitation), PEM)
	link.set_process(false) # only feed advances it
	if result != OK or link._connection.socket_opened(link._socket_id) != 0:
		push_error("FAIL: the preview of the test did not connect: %s" % link.status_text())
	link._process(0.0)
	return link


## The message that the editor gets about what this player plays, whoever started it; "" when there is nothing to say.
static func statistics_message(player: Node, sequence: int) -> String:
	var stand_in: Node = ClassDB.instantiate(&"LiberaFxEffect")
	player.get_tree().root.add_child(stand_in)
	var link := start(stand_in)
	link.stands_in = true
	link._package_preview._player = player
	link.feed([frame(1, sequence, 0, 0.0, PackedByteArray([1]))])
	var found: String = link.statistics()
	link._package_preview._player = stand_in
	link.disconnect_preview()
	link.free()
	stand_in.free()
	return found


## These messages come in, and one frame passes. False when the preview reported a problem or the connection ended.
func feed(messages: Array, seconds := 0.0) -> bool:
	sent.clear()
	problems.clear()
	for message: PackedByteArray in messages:
		for from in range(0, message.size(), _connection.get_maximum_message()):
			if _connection.socket_received(_socket_id, message.slice(from, from + _connection.get_maximum_message()), false) != 0:
				return false
	_process(seconds)
	return problems.is_empty() and get_state() == State.CONNECTED


func asked_for_package() -> bool:
	return sent.has('{"type":"resync"}')


func statistics() -> String:
	for text in sent:
		if text.begins_with('{"type":"statistics"'):
			return text
	return ""


static func frame(kind: int, sequence: int, baseline: int, time: float, payload := PackedByteArray()) -> PackedByteArray:
	var bytes := "LFXP".to_utf8_buffer()
	bytes.resize(48)
	bytes.encode_u16(4, 1)
	bytes.encode_u16(6, kind)
	bytes.encode_u64(8, sequence)
	bytes.encode_u64(16, baseline)
	bytes.encode_double(24, time)
	bytes.encode_double(32, 0.0 if kind in [4, 5] else 1.0) # a control or scene message has no playback
	bytes.encode_u32(44, payload.size())
	bytes.append_array(payload)
	return bytes


static func control(message: Dictionary) -> PackedByteArray:
	return frame(4, 0, 0, 0.0, JSON.stringify(message).to_utf8_buffer())


func _on_socket_open(id: int, _url: String, _certificate: String, _token: String) -> bool:
	_socket_id = id
	return true


func _on_socket_send(_id: int, text: String) -> bool:
	sent.append(text)
	return true


func _on_package(package: PackedByteArray, time: float) -> String:
	return "" if stands_in else super(package, time)
