extends SceneTree
## #574: the live preview's connection trusts the certificate of the invitation and no other. A small TLS server stands for the
## editor: with the invited certificate it gets the request and the token in it, with another one it gets nothing.

const TOKEN := "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
const LivePreview := preload("liberafx_live_preview.gd")

var failures := 0


func _initialize() -> void:
	run.call_deferred()


func run() -> void:
	var player: Node = ClassDB.instantiate(&"LiberaFxEffect")
	root.add_child(player)
	var invited := make_certificate()
	var other := make_certificate() # the same name and dates, another key
	var link := LivePreview.new()
	root.add_child(link)

	check(link.connect_package_local(player, invitation(9, invited), other["pem"]) == ERR_UNAUTHORIZED,
			"a pasted certificate that is not the invited one is refused at once")
	check(link.connect_package_local(player, invitation(9, invited), "no certificate") == ERR_UNAUTHORIZED, "text that is no certificate is refused")
	var elsewhere: Dictionary = JSON.parse_string(invitation(9, invited))
	elsewhere["host"] = "192.0.2.1"
	check(link.connect_package_local(player, JSON.stringify(elsewhere), invited["pem"]) == ERR_INVALID_DATA, "another computer is refused")

	var right := await serve(link, player, invited, invited)
	check(right.contains("X-LiberaFx-Preview-Token: " + TOKEN) and right.begins_with("GET /preview?protocol=3&godotPackagePreview=1 HTTP/1.1"),
			"the invited editor gets the request with the token: " + right)
	link.disconnect_preview()
	var wrong := await serve(link, player, invited, other)
	check(wrong.is_empty(), "a server with another certificate gets nothing: " + wrong)
	check(link.get_state() == LivePreview.State.DISCONNECTED and link.status_text() == "Could not connect to LIBERA FX.",
			"and the connection is over, without another attempt: %d, %s" % [link.get_state(), link.status_text()])
	link.queue_free()
	player.queue_free()
	if failures == 0:
		print("PASS: live preview trust")
	quit(0 if failures == 0 else 1)


## What a server with `shown` could read of a connection that was invited to `invited`.
func serve(link: LivePreview, player: Node, invited: Dictionary, shown: Dictionary) -> String:
	var listener := TCPServer.new()
	if not check(listener.listen(0, "127.0.0.1") == OK, "the test listens"):
		return ""
	check(link.connect_package_local(player, invitation(listener.get_local_port(), invited), invited["pem"]) == OK, "the invitation is taken")
	var tcp: StreamPeerTCP
	var tls: StreamPeerTLS
	var read := ""
	var deadline := Time.get_ticks_msec() + 15000
	while Time.get_ticks_msec() < deadline and not read.contains("\r\n\r\n") and link.get_state() == LivePreview.State.CONNECTING:
		if tcp == null and listener.is_connection_available():
			tcp = listener.take_connection()
			tls = StreamPeerTLS.new()
			tls.accept_stream(tcp, TLSOptions.server(shown["key"], shown["certificate"]))
		if tls != null:
			read += readable(tls)
		await process_frame
	check(tcp != null, "the preview came to the server")
	if tls != null:
		for index in 10: # what might still be on its way
			read += readable(tls)
			await process_frame
	listener.stop()
	return read


func readable(tls: StreamPeerTLS) -> String:
	if tls.get_status() in [StreamPeerTLS.STATUS_HANDSHAKING, StreamPeerTLS.STATUS_CONNECTED]:
		tls.poll()
	if tls.get_status() != StreamPeerTLS.STATUS_CONNECTED or tls.get_available_bytes() == 0:
		return ""
	return tls.get_data(tls.get_available_bytes())[1].get_string_from_ascii()


func make_certificate() -> Dictionary:
	var crypto := Crypto.new()
	var key := crypto.generate_rsa(2048)
	var certificate := crypto.generate_self_signed_certificate(key, "CN=localhost", "20260101000000", "20491231000000")
	return {"key": key, "certificate": certificate, "pem": certificate.save_to_string()}


func invitation(port: int, certificate: Dictionary) -> String:
	var pem: String = certificate["pem"].strip_edges()
	var der := Marshalls.base64_to_raw("".join(pem.split("\n").slice(1, -1)).replace("\r", ""))
	var hash := HashingContext.new()
	hash.start(HashingContext.HASH_SHA256)
	hash.update(der)
	return JSON.stringify({"type": "liberafx_preview_connection", "version": 1, "host": "localhost", "port": port,
			"accessToken": TOKEN, "certificateFingerprint": hash.finish().hex_encode()})


func check(condition: bool, label: String) -> bool:
	if not condition:
		failures += 1
		push_error("FAIL: " + label)
	return condition
