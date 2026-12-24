#if UNITY_EDITOR
using System;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Explicit Unity Editor client for the desktop's existing certificate-pinned PreviewHost.
    /// Credentials live only in this window's memory and are never logged or saved to EditorPrefs.
    /// </summary>
    public sealed class LiberaFxUnityResourceIdentityConnection : EditorWindow
    {
        private const int HeaderSize = 48;
        private const int MaxPayload = 1024 * 1024;
        private const int MaxPreviewFrame = 16 * 1024 * 1024;
        private string endpoint = "wss://127.0.0.1:8766/preview?protocol=3";
        private string accessToken = "";
        private string certificateFingerprint = "";
        private string status = "Disconnected";
        private WebSocket socket;
        private CancellationTokenSource cancellation;
        private readonly ConcurrentQueue<byte[]> requests = new ConcurrentQueue<byte[]>();
        private readonly ConcurrentQueue<byte[]> previewFrames = new ConcurrentQueue<byte[]>();
        private readonly ConcurrentQueue<string> diagnostics = new ConcurrentQueue<string>();
        private readonly SemaphoreSlim sendGate = new SemaphoreSlim(1, 1);
        private bool connecting;
        private bool disposed;
        private bool showLivePreview = true;
        private int queuedPreviewBytes;
        private LiberaFxUnityWssPreview preview;
        private ulong programSequence;          // #263: the last program the preview applied
        private string lastStatistics;          // #263: the last "statistics" message sent
        private double nextStatistics;
        internal GameObject PreviewObject => preview?.PreviewObject;
        internal string Status => status;

        // #237 one-button connect, as Unreal's "Connect to Libera": discovery finds LIBERA FX on this PC.
        private const string AutoConnectKey = "LiberaFx.Preview.AutoConnect";
        private Task<System.Collections.Generic.List<LiberaFxPreviewDiscovery.Candidate>> discovery;
        private string discoveryError;
        private System.Collections.Generic.List<LiberaFxPreviewDiscovery.Candidate> candidates =
            new System.Collections.Generic.List<LiberaFxPreviewDiscovery.Candidate>();
        private bool showAdvanced;
        internal bool IsDiscovering => discovery != null;
        internal int CandidateCount => candidates.Count;

        [MenuItem("Tools/LiberaFx/Preview/Connect to LIBERA FX")]
        [MenuItem("Tools/LiberaFx/Resources/Connect to LIBERA FX")]
        private static void Open()
        {
            var window = GetWindow<LiberaFxUnityResourceIdentityConnection>();
            window.titleContent = new GUIContent("LIBERA FX Preview");
            window.minSize = new Vector2(460, 240);
            window.Show();
        }

        [InitializeOnLoadMethod]
        private static void ConnectOnStartup()
        {
            if (Application.isBatchMode || !EditorPrefs.GetBool(AutoConnectKey, false) || SessionState.GetBool(AutoConnectKey, false)) return;
            SessionState.SetBool(AutoConnectKey, true); // once per editor session, not on every script reload
            EditorApplication.delayCall += () =>
            {
                var window = GetWindow<LiberaFxUnityResourceIdentityConnection>();
                window.titleContent = new GUIContent("LIBERA FX Preview");
                window.Show();
                window.Discover();
            };
        }

        /// <summary>Finds LIBERA FX on this PC (off the main thread); one editor connects at once, several show a picker.</summary>
        internal void Discover()
        {
            if (discovery != null || socket != null || connecting) return;
            var overridePipe = LiberaFxPreviewDiscovery.OverridePipe();
            candidates.Clear();
            status = "Finding LIBERA FX on this PC…";
            discovery = Task.Run(() =>
            {
                var found = LiberaFxPreviewDiscovery.Discover(overridePipe, out var error);
                discoveryError = error;
                return found;
            });
            EditorApplication.update += PollDiscovery;
            Repaint();
        }

        private void PollDiscovery()
        {
            if (discovery == null || !discovery.IsCompleted) return;
            EditorApplication.update -= PollDiscovery;
            candidates = discovery.Status == TaskStatus.RanToCompletion ? discovery.Result :
                new System.Collections.Generic.List<LiberaFxPreviewDiscovery.Candidate>();
            discovery = null;
            if (candidates.Count == 1) ConnectCandidate(0);
            else status = candidates.Count == 0 ? discoveryError ?? "No LIBERA FX found." : "Several LIBERA FX editors found. Pick one.";
            Repaint();
        }

        internal void ConnectCandidate(int index)
        {
            if (index < 0 || index >= candidates.Count) return;
            var invitation = candidates[index].invitation;
            candidates.Clear();
            if (ApplyInvitation(invitation)) _ = ConnectAsync();
        }

        private void OnGUI()
        {
            EditorGUILayout.LabelField("Connect this Unity Editor to LIBERA FX.", EditorStyles.wordWrappedLabel);
            using (new EditorGUI.DisabledScope(socket != null || connecting))
            {
                showLivePreview = EditorGUILayout.ToggleLeft("Play the desktop preview in the Scene view", showLivePreview);
            }
            using (new EditorGUILayout.HorizontalScope())
            {
                using (new EditorGUI.DisabledScope(socket != null || connecting || discovery != null))
                {
                    if (GUILayout.Button(new GUIContent("Connect to LIBERA FX",
                        "Find LIBERA FX running on this PC and connect securely."))) Discover();
                }
                if (candidates.Count > 1 && GUILayout.Button("Select LIBERA FX"))
                {
                    var menu = new GenericMenu();
                    for (var index = 0; index < candidates.Count; index++)
                    {
                        var chosen = index;
                        menu.AddItem(new GUIContent("LIBERA FX process " + candidates[index].pipe.Substring(LiberaFxPreviewDiscovery.Prefix.Length)),
                            false, () => ConnectCandidate(chosen));
                    }
                    menu.ShowAsContext();
                }
                using (new EditorGUI.DisabledScope(socket == null))
                    if (GUILayout.Button("Disconnect")) Disconnect("Disconnected");
                EditorGUI.BeginChangeCheck();
                var auto = GUILayout.Toggle(EditorPrefs.GetBool(AutoConnectKey, false), "Connect on startup");
                if (EditorGUI.EndChangeCheck()) EditorPrefs.SetBool(AutoConnectKey, auto);
            }
            EditorGUILayout.HelpBox(status, MessageType.Info);
            showAdvanced = EditorGUILayout.Foldout(showAdvanced, "Advanced: Paste Connection", true);
            if (showAdvanced)
            {
                endpoint = EditorGUILayout.TextField("WSS endpoint", endpoint);
                accessToken = EditorGUILayout.PasswordField("Preview token", accessToken);
                certificateFingerprint = EditorGUILayout.TextField("TLS SHA-256 fingerprint", certificateFingerprint);
                using (new EditorGUILayout.HorizontalScope())
                using (new EditorGUI.DisabledScope(socket != null || connecting))
                {
                    if (GUILayout.Button("Paste Connection")) PasteInvitation(EditorGUIUtility.systemCopyBuffer);
                    if (GUILayout.Button("Connect")) _ = ConnectAsync();
                }
                EditorGUILayout.HelpBox(
                    "Copy the connection information in LIBERA FX > Preview Connections. The certificate is accepted only " +
                    "when its exact fingerprint matches. The token is not persisted.", MessageType.None);
            }
            if (preview != null) PlacementGUI();
        }

        // #239 Place at (as Godot's): the world origin, or the GameObject selected when it is chosen, followed as it moves.
        private void PlacementGUI()
        {
            using (new EditorGUILayout.HorizontalScope())
            {
                EditorGUILayout.LabelField(new GUIContent("Place at",
                    "Where the preview plays in the Scene view. Selected GameObject: the effect follows the GameObject " +
                    "selected when you choose it."), GUILayout.Width(60));
                var following = preview?.Follow;
                var choice = EditorGUILayout.Popup(following ? 1 : 0, new[] { "World origin", "Selected GameObject" });
                if (preview != null && choice != (following ? 1 : 0))
                {
                    var selected = Selection.activeTransform;
                    if (choice == 1 && !selected) status = "Select a GameObject first, then choose Selected GameObject.";
                    else preview.PlaceAt(choice == 1 ? selected : null);
                }
                if (following) EditorGUILayout.LabelField(following.name, GUILayout.MaxWidth(160));
                using (new EditorGUI.DisabledScope(preview?.Root == null))
                    if (GUILayout.Button(new GUIContent("Frame", "Frame the preview in the last active Scene view.")))
                        SceneView.lastActiveSceneView?.LookAt(preview.Root.position);
            }
        }

        private void PasteInvitation(string json)
        {
            if (string.IsNullOrWhiteSpace(json))
            {
                status = "Clipboard is empty. Copy manual connection information from LIBERA FX first.";
                Repaint();
                return;
            }
            if (ApplyInvitation(json.Trim())) status = "Pasted connection invitation. Click Connect.";
            Repaint();
        }

        /// <summary>Fills endpoint, token and fingerprint from an invitation (Core reads it).</summary>
        internal bool ApplyInvitation(string json)
        {
            var invitation = NativePreview.ParseInvitation(json, out var reason);
            if (invitation == null)
            {
                status = "Not a valid LIBERA FX connection invitation" + (string.IsNullOrEmpty(reason) ? "." : ": " + reason);
                return false;
            }
            endpoint = "wss://" + invitation.host + ":" + invitation.port.ToString(CultureInfo.InvariantCulture) + "/preview?protocol=3";
            accessToken = invitation.accessToken;
            certificateFingerprint = invitation.certificateFingerprint;
            return true;
        }

        internal string Endpoint => endpoint;
        internal string Fingerprint => certificateFingerprint;

        private async Task ConnectAsync()
        {
            if (socket != null || connecting || disposed) return;
            if (!Uri.TryCreate(endpoint, UriKind.Absolute, out var uri) || uri.Scheme != "wss" ||
                uri.AbsolutePath != "/preview" || uri.Query != "?protocol=3" ||
                accessToken.Length != 64 || !IsHex(accessToken) ||
                certificateFingerprint.Length != 64 || !IsHex(certificateFingerprint))
            {
                status = "Supply the protocol-3 WSS endpoint, preview token, and 64-character SHA-256 fingerprint.";
                Repaint();
                return;
            }

            WebSocket candidate = null;
            var stop = new CancellationTokenSource();
            var expectedFingerprint = NormalizeHex(certificateFingerprint);
            connecting = true;
            status = "Connecting…";
            Repaint();
            try
            {
                var connectionUri = showLivePreview
                    ? new UriBuilder(uri) { Query = "protocol=3&unityPackagePreview=1" }.Uri : uri;
                candidate = await OpenPinnedWebSocketAsync(connectionUri, accessToken, expectedFingerprint, stop.Token);
                var acceptedCapabilities = showLivePreview
                    ? "\"assets\",\"resourceIdentity\",\"assetImport\",\"unityPackagePreview\",\"statistics\""
                    : "\"assets\",\"resourceIdentity\",\"assetImport\"";
                // #450: where written pictures belong; a folder longer than the editor reads stays out.
                var project = System.IO.Path.GetDirectoryName(Application.dataPath)?.Replace('\\', '/') ?? "";
                var folder = project.Length is 0 or > 512 ? "" : ",\"projectFolder\":\"" + project + "\"";
                var hello = Encoding.UTF8.GetBytes(
                    "{\"type\":\"hello\",\"engine\":\"Unity\",\"role\":\"editor\",\"version\":1," +
                    "\"capabilities\":[" + acceptedCapabilities + "],\"viewerName\":\"Unity Editor\"" + folder + "}");
                await candidate.SendAsync(new ArraySegment<byte>(hello), WebSocketMessageType.Text, true, stop.Token);
                if (disposed)
                {
                    throw new OperationCanceledException();
                }
                if (showLivePreview)
                {
                    preview = new LiberaFxUnityWssPreview();
                }
                socket = candidate;
                cancellation = stop;
                connecting = false;
                status = "Connected · Unity project identity and exact resource queries are available.";
                EditorApplication.update += Pump;
                _ = ReceiveLoopAsync(candidate, stop.Token);
                Repaint();
            }
            catch (Exception error)
            {
                stop.Cancel();
                stop.Dispose();
                candidate?.Dispose();
                connecting = false;
                status = "Connection failed (" + error.GetBaseException().Message +
                    "). Verify the WSS endpoint, preview-only token, and certificate fingerprint.";
                Repaint();
            }
        }

        // Unity's ClientWebSocket ignores RemoteCertificateValidationCallback: UnityTLS refuses the preview host's
        // self-signed certificate before any callback runs ("UNITYTLS_X509VERIFY_FLAG_NOT_TRUSTED"), so the pinned
        // fingerprint was never checked and every connection failed. SslStream does call its callback, so the client
        // opens TLS itself, pins the certificate there, sends the WebSocket upgrade (with the preview token header)
        // and runs the WebSocket over that stream.
        private static async Task<WebSocket> OpenPinnedWebSocketAsync(Uri uri, string token, string fingerprint,
            CancellationToken stop)
        {
            var addresses = await Dns.GetHostAddressesAsync(uri.Host);
            if (addresses.Length == 0) throw new InvalidOperationException("The preview host name did not resolve.");
            var tcp = new Socket(addresses[0].AddressFamily, SocketType.Stream, ProtocolType.Tcp);
            Stream stream = null;
            try
            {
                await tcp.ConnectAsync(addresses[0], uri.Port);
                var tls = new SslStream(new NetworkStream(tcp, true), false, (sender, certificate, chain, errors) =>
                    certificate != null && FingerprintMatches(certificate, fingerprint));
                stream = tls;
                await tls.AuthenticateAsClientAsync(uri.Host);
                var key = Convert.ToBase64String(Guid.NewGuid().ToByteArray());
                var request = Encoding.ASCII.GetBytes(
                    "GET " + uri.PathAndQuery + " HTTP/1.1\r\nHost: " + uri.Authority +
                    "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + key +
                    "\r\nX-LiberaFx-Preview-Token: " + token + "\r\n\r\n");
                await tls.WriteAsync(request, 0, request.Length, stop);
                await tls.FlushAsync(stop);
                var lines = (await ReadUpgradeResponseAsync(tls, stop)).Split(new[] { "\r\n" }, StringSplitOptions.None);
                string expectedAccept;
                using (var sha = SHA1.Create())
                    expectedAccept = Convert.ToBase64String(sha.ComputeHash(
                        Encoding.ASCII.GetBytes(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11")));
                var accepted = false;
                foreach (var line in lines)
                {
                    var colon = line.IndexOf(':');
                    if (colon > 0 && string.Equals(line.Substring(0, colon).Trim(), "Sec-WebSocket-Accept",
                            StringComparison.OrdinalIgnoreCase))
                        accepted = line.Substring(colon + 1).Trim() == expectedAccept;
                }
                if (!lines[0].StartsWith("HTTP/1.1 101", StringComparison.Ordinal) || !accepted)
                    throw new InvalidOperationException("The preview host refused the WebSocket upgrade: " + lines[0]);
                return WebSocket.CreateFromStream(tls, false, null, TimeSpan.FromSeconds(30));
            }
            catch
            {
                if (stream != null) stream.Dispose();
                else tcp.Dispose();
                throw;
            }
        }

        // The upgrade response headers, up to the blank line; nothing after it is read, so the stream continues with
        // the first WebSocket frame.
        private static async Task<string> ReadUpgradeResponseAsync(Stream stream, CancellationToken stop)
        {
            var bytes = new System.Collections.Generic.List<byte>(256);
            var one = new byte[1];
            while (bytes.Count < 16 * 1024)
            {
                if (await stream.ReadAsync(one, 0, 1, stop) != 1)
                    throw new InvalidOperationException("The preview host closed the connection during the upgrade.");
                bytes.Add(one[0]);
                var count = bytes.Count;
                if (count >= 4 && bytes[count - 4] == '\r' && bytes[count - 3] == '\n' && bytes[count - 2] == '\r' &&
                    bytes[count - 1] == '\n')
                    return Encoding.ASCII.GetString(bytes.ToArray(), 0, count - 4);
            }
            throw new InvalidOperationException("The preview host's upgrade response is too long.");
        }

        internal Task ConnectAsync(string previewEndpoint, string previewToken, string fingerprint,
            bool enableLivePreview = false)
        {
            endpoint = previewEndpoint;
            accessToken = previewToken;
            certificateFingerprint = fingerprint;
            showLivePreview = enableLivePreview;
            return ConnectAsync();
        }

        internal bool IsConnected => socket?.State == WebSocketState.Open;

        private async Task ReceiveLoopAsync(WebSocket client, CancellationToken stop)
        {
            var buffer = new byte[MaxPreviewFrame + 1];
            try
            {
                while (!stop.IsCancellationRequested && client.State == WebSocketState.Open)
                {
                    var length = 0;
                    var messageType = WebSocketMessageType.Close;
                    var fragments = 0;
                    WebSocketReceiveResult result;
                    do
                    {
                        result = await client.ReceiveAsync(new ArraySegment<byte>(buffer, length, buffer.Length - length), stop);
                        messageType = result.MessageType;
                        if (messageType == WebSocketMessageType.Close) return;
                        length += result.Count;
                        if (length > buffer.Length - 1 || ++fragments > 1024) return;
                    } while (!result.EndOfMessage);

                    if (messageType == WebSocketMessageType.Binary && TryGetIdentityRequest(buffer, length, out var payload))
                    {
                        if (requests.Count >= 16)
                        {
                            diagnostics.Enqueue("Resource identity request queue is full.");
                            continue;
                        }
                        requests.Enqueue(payload);
                    }
                    else if (showLivePreview && messageType == WebSocketMessageType.Binary && length >= HeaderSize)
                    {
                        if (queuedPreviewBytes + length > MaxPreviewFrame * 2 || previewFrames.Count >= 128)
                        {
                            diagnostics.Enqueue("Unity preview queue is full; reconnect to resynchronize.");
                            return;
                        }
                        previewFrames.Enqueue(buffer.AsSpan(0, length).ToArray());
                        queuedPreviewBytes += length;
                    }
                }
            }
            catch (OperationCanceledException) { }
            catch (Exception)
            {
                diagnostics.Enqueue("Preview connection failed. Check the endpoint, certificate pin, and editor state.");
            }
            finally
            {
                if (socket == client)
                {
                    Disconnect("Preview connection closed.");
                }
            }
        }

        // A resource identity request: a scene frame (Core decodes it, libera_preview_decode_frame) whose JSON type starts
        // with resource_identity_. Other preview frames go to the preview.
        private static bool TryGetIdentityRequest(byte[] frame, int length, out byte[] payload)
        {
            payload = null;
            if (!NativePreview.Decode(frame, length, out var decoded, out var bytes) || decoded.kind != NativePreview.FrameScene ||
                bytes.Length > MaxPayload)
                return false;
            UnityResourceIdentityRequest command;
            try { command = JsonUtility.FromJson<UnityResourceIdentityRequest>(Encoding.UTF8.GetString(bytes)); }
            catch (ArgumentException) { return false; }
            if (command == null || string.IsNullOrEmpty(command.type) ||
                !command.type.StartsWith("resource_identity_", StringComparison.Ordinal))
                return false;
            payload = bytes;
            return true;
        }

        private void Pump()
        {
            while (diagnostics.TryDequeue(out var diagnostic))
            {
                status = diagnostic;
                Repaint();
            }
            var client = socket;
            var stop = cancellation;
            if (client == null || stop == null || client.State != WebSocketState.Open) return;
            while (requests.TryDequeue(out var payload))
            {
                string response;
                try
                {
                    response = LiberaFxUnityResourceIdentityAdapter.ProcessRequest(Encoding.UTF8.GetString(payload));
                }
                catch (Exception)
                {
                    UnityResourceIdentityRequest request = null;
                    try { request = JsonUtility.FromJson<UnityResourceIdentityRequest>(Encoding.UTF8.GetString(payload)); }
                    catch (ArgumentException) { }
                    var operation = request == null ? "invalid" : request.type switch
                    {
                        "resource_identity_project" => request.operation,
                        "resource_identity_probe" => "probe",
                        "resource_identity_schema" => "schema",
                        "resource_identity_deliver" => "deliver",
                        _ => "invalid"
                    };
                    response = JsonUtility.ToJson(new UnityResourceIdentityReply
                    {
                        requestId = request?.requestId ?? "",
                        operation = operation,
                        status = "QueryFailure",
                        detail = "Unity Editor resource identity request failed."
                    });
                }
                _ = SendResponseAsync(client, response, stop.Token);
            }
            while (previewFrames.TryDequeue(out var frame))
            {
                queuedPreviewBytes -= frame.Length;
                try
                {
                    var changed = preview.Apply(frame, out var sequence, out var error);
                    if (preview.TakeResyncRequest())
                        _ = SendResponseAsync(client, "{\"type\":\"resync\"}", stop.Token);
                    if (changed || error != null)
                    {
                        status = error ?? "Connected · the effect plays in the Scene view.";
                        Repaint();
                    }
                    if (sequence != 0)
                    {
                        programSequence = sequence;
                        _ = SendResponseAsync(client, "{\"type\":\"package_preview_ack\",\"programSequence\":" +
                            sequence.ToString(CultureInfo.InvariantCulture) + "}", stop.Token);
                    }
                }
                catch (Exception error)
                {
                    // A program frame (kind 1) that stops in its first step has no acknowledgement; its sequence is at 8.
                    SendStatistics(client, stop, frame.Length >= 16 && frame[6] == 1 && frame[7] == 0 ? BitConverter.ToUInt64(frame, 8) : programSequence);
                    preview.Clear();
                    status = "Unity preview could not apply the package: " + error.Message;
                    Repaint();
                }
            }
            SendStatistics(client, stop);
            // #239 the effect plays in the Scene view: follow Place at, step toward the preview time and repaint.
            try { preview?.Tick(); }
            catch (Exception error)
            {
                SendStatistics(client, stop, programSequence);
                preview.Clear();
                status = "Unity preview stopped: " + error.Message;
                Repaint();
            }
        }

        // #263: the previewed effect's counters, when they changed (once a second at most). Nothing is sent until a
        // counter is nonzero; afterwards every change, a return to zero included (a new program starts a new host).
        // failed (#445): the program that an error has just stopped; its message does not wait.
        private void SendStatistics(WebSocket client, CancellationTokenSource stop, ulong failed = 0)
        {
            var sequence = failed != 0 ? failed : programSequence;
            if (preview == null || sequence == 0 || failed == 0 && EditorApplication.timeSinceStartup < nextStatistics) return;
            nextStatistics = EditorApplication.timeSinceStartup + 1.0;
            var message = preview.StatisticsMessage(sequence);
            if (message == null || message == lastStatistics || failed != 0 && !message.Contains("\"failure\":")) return;
            if (lastStatistics == null && message.Contains("\"counters\":{}") && !message.Contains("\"effects\":")) return;
            lastStatistics = message;
            _ = SendResponseAsync(client, message, stop.Token);
        }

        private async Task SendResponseAsync(WebSocket client, string response, CancellationToken stop)
        {
            var bytes = Encoding.UTF8.GetBytes(response);
            if (bytes.Length == 0 || bytes.Length > MaxPayload)
            {
                diagnostics.Enqueue("Resource identity response exceeded the transport limit.");
                return;
            }
            try
            {
                await sendGate.WaitAsync(stop);
                try { await client.SendAsync(new ArraySegment<byte>(bytes), WebSocketMessageType.Text, true, stop); }
                finally { sendGate.Release(); }
            }
            catch (OperationCanceledException) { diagnostics.Enqueue("Resource identity response could not be sent."); }
            catch (WebSocketException) { diagnostics.Enqueue("Resource identity response could not be sent."); }
            catch (ObjectDisposedException) { diagnostics.Enqueue("Resource identity response could not be sent."); }
        }

        private void Disconnect(string message)
        {
            EditorApplication.update -= Pump;
            cancellation?.Cancel();
            if (socket != null)
            {
                try { socket.Abort(); } catch { }
                socket.Dispose();
            }
            socket = null;
            connecting = false;
            programSequence = 0;
            lastStatistics = null;
            cancellation?.Dispose();
            cancellation = null;
            requests.Clear();
            previewFrames.Clear();
            queuedPreviewBytes = 0;
            preview?.Dispose();
            preview = null;
            status = message;
            Repaint();
        }

        private void OnDisable()
        {
            EditorApplication.update -= PollDiscovery;
            discovery = null;
            disposed = true;
            Disconnect("Disconnected");
        }

        private static bool IsHex(string value)
        {
            foreach (var character in value)
                if (!Uri.IsHexDigit(character)) return false;
            return true;
        }

        private static string NormalizeHex(string value) => value.Replace(":", "").Replace("-", "")
            .ToUpperInvariant();

        private static bool FingerprintMatches(System.Security.Cryptography.X509Certificates.X509Certificate certificate,
            string expected)
        {
            using (var sha = SHA256.Create())
            {
                var actual = BitConverter.ToString(sha.ComputeHash(certificate.GetRawCertData())).Replace("-", "");
                return string.Equals(actual, expected, StringComparison.OrdinalIgnoreCase);
            }
        }

    }
}
#endif
