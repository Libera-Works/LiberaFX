#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Globalization;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The window that connects this Unity Editor with LIBERA FX. LiberaFxLivePreview has the connection, LiberaFxUnityWssPreview
    /// the effect. Credentials live only in this window's memory and are never logged or saved to EditorPrefs.
    /// </summary>
    public sealed class LiberaFxUnityResourceIdentityConnection : EditorWindow
    {
        private const string InvitationType = "liberafx_preview_connection";
        private string endpoint = "wss://127.0.0.1:8766/preview?protocol=3";
        private string accessToken = "";
        private string certificateFingerprint = "";
        private bool showLivePreview = true;
        private LiberaFxLivePreview live;
        private LiberaFxUnityWssPreview preview;
        private LiberaFxPreviewPictures pictures; // #400
        [NonSerialized] private string notice; // of this window, until the connection has something new to say
        [NonSerialized] private string shownStatus;
        private double lastTick;
        internal GameObject PreviewObject => preview?.PreviewObject;
        internal string Status => notice ?? live?.StatusText ?? "Disconnected";

        // #237 one-button connect, as Unreal's "Connect to Libera": discovery finds LIBERA FX on this PC.
        private const string AutoConnectKey = "LiberaFx.Preview.AutoConnect";
        private bool showAdvanced;
        private bool Busy => live != null && live.CurrentState != LiberaFxLivePreview.State.Disconnected;

        [MenuItem("Tools/LiberaFx/Preview/Connect to LIBERA FX")]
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

        /// <summary>The pipe of a test: the LIBERAFX_PREVIEW_DISCOVERY_PIPE variable or -LiberaPreviewDiscoveryPipe=.</summary>
        internal static string TestPipe()
        {
            const string argumentName = "-LiberaPreviewDiscoveryPipe=";
            var name = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_DISCOVERY_PIPE") ?? "";
            foreach (var argument in Environment.GetCommandLineArgs())
                if (argument.StartsWith(argumentName, StringComparison.Ordinal)) name = argument.Substring(argumentName.Length);
            return name;
        }

        /// <summary>Finds LIBERA FX on this PC; one editor connects at once, several show a picker. Does not wait.</summary>
        internal void Discover()
        {
            if (!Busy && Begin()) live.Discover(TestPipe());
        }

        /// <summary>Connects with what the user copied in LIBERA FX. False: it is not valid.</summary>
        internal bool Connect(string invitation, bool enableLivePreview)
        {
            showLivePreview = enableLivePreview;
            return !Busy && Begin() && live.Connect(invitation);
        }

        // A new session: whether the effect plays is part of the greeting.
        private bool Begin()
        {
            End();
            notice = shownStatus = null;
            try
            {
                preview = showLivePreview ? new LiberaFxUnityWssPreview() : null;
                pictures = new LiberaFxPreviewPictures(text => live.Send(text) == NativeResult.Ok, () => live.HasRoom);
                live = new LiberaFxLivePreview(preview, question => pictures.Take(question, preview?.QualityTier ?? -1) ? null : Answer(question));
            }
            catch (Exception error) when (error is DllNotFoundException || error is EntryPointNotFoundException ||
                error is InvalidOperationException || error is TypeInitializationException)
            {
                Debug.LogException(error);
                End();
                notice = "The LIBERA FX package is not complete: its live preview library did not load. Install the package again.";
                return false;
            }
            lastTick = EditorApplication.timeSinceStartup;
            EditorApplication.update += Tick;
            return true;
        }

        private void End()
        {
            EditorApplication.update -= Tick;
            pictures?.Dispose();
            pictures = null;
            live?.Dispose();
            live = null;
            preview?.Dispose();
            preview = null;
        }

        private void Tick()
        {
            var now = EditorApplication.timeSinceStartup;
            live.Tick(now - lastTick);
            lastTick = now;
            if (live.CurrentState == LiberaFxLivePreview.State.Connected) pictures.Tick();
            else pictures.End();
            var text = live.StatusText;
            if (text == shownStatus) return;
            if (shownStatus != null) notice = null;
            shownStatus = text;
            Repaint();
        }

        private void OnGUI()
        {
            EditorGUILayout.LabelField("Connect this Unity Editor to LIBERA FX.", EditorStyles.wordWrappedLabel);
            using (new EditorGUI.DisabledScope(Busy))
            {
                showLivePreview = EditorGUILayout.ToggleLeft("Play the desktop preview in the Scene view", showLivePreview);
            }
            using (new EditorGUILayout.HorizontalScope())
            {
                using (new EditorGUI.DisabledScope(Busy))
                {
                    if (GUILayout.Button(new GUIContent("Connect to LIBERA FX",
                        "Find LIBERA FX running on this PC and connect securely."))) Discover();
                }
                if (live?.CurrentState == LiberaFxLivePreview.State.Choose && GUILayout.Button("Select LIBERA FX"))
                {
                    var menu = new GenericMenu();
                    foreach (var (process, pipe) in live.Candidates)
                        menu.AddItem(new GUIContent(process != 0 ? "LIBERA FX process " + process : pipe), false, () => live?.Select(pipe));
                    menu.ShowAsContext();
                }
                using (new EditorGUI.DisabledScope(!Busy))
                    if (GUILayout.Button("Disconnect")) live.Disconnect();
                EditorGUI.BeginChangeCheck();
                var auto = GUILayout.Toggle(EditorPrefs.GetBool(AutoConnectKey, false), "Connect on startup");
                if (EditorGUI.EndChangeCheck()) EditorPrefs.SetBool(AutoConnectKey, auto);
            }
            EditorGUILayout.HelpBox(Status, MessageType.Info);
            showAdvanced = EditorGUILayout.Foldout(showAdvanced, "Advanced: Paste Connection", true);
            if (showAdvanced)
            {
                endpoint = EditorGUILayout.TextField("WSS endpoint", endpoint);
                accessToken = EditorGUILayout.PasswordField("Preview token", accessToken);
                certificateFingerprint = EditorGUILayout.TextField("TLS SHA-256 fingerprint", certificateFingerprint);
                using (new EditorGUILayout.HorizontalScope())
                using (new EditorGUI.DisabledScope(Busy))
                {
                    if (GUILayout.Button("Paste Connection")) PasteInvitation(EditorGUIUtility.systemCopyBuffer);
                    if (GUILayout.Button("Connect")) ConnectFields();
                }
                EditorGUILayout.HelpBox(
                    "Copy the connection information in LIBERA FX > Preview Connections. The certificate is accepted only " +
                    "when its exact fingerprint matches. The token is not persisted.", MessageType.None);
            }
            if (preview != null && Busy) PlacementGUI();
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
                    if (choice == 1 && !selected) notice = "Select a GameObject first, then choose Selected GameObject.";
                    else
                    {
                        notice = null;
                        preview.PlaceAt(choice == 1 ? selected : null);
                    }
                }
                if (following) EditorGUILayout.LabelField(following.name, GUILayout.MaxWidth(160));
                using (new EditorGUI.DisabledScope(preview?.Root == null))
                    if (GUILayout.Button(new GUIContent("Frame", "Frame the preview in the last active Scene view.")))
                        SceneView.lastActiveSceneView?.LookAt(preview.Root.position);
            }
        }

        [Serializable]
        private sealed class Invitation
        {
            public string type = InvitationType;
            public int version = 1;
            public string host = "";
            public int port;
            public string accessToken = "";
            public string certificateFingerprint = "";
        }

        private void PasteInvitation(string json)
        {
            if (string.IsNullOrWhiteSpace(json))
                notice = "Clipboard is empty. Copy manual connection information from LIBERA FX first.";
            else if (ApplyInvitation(json.Trim())) notice = "Pasted connection invitation. Click Connect.";
            Repaint();
        }

        /// <summary>Fills endpoint, token and fingerprint from an invitation, to change the host. Core checks them at Connect.</summary>
        internal bool ApplyInvitation(string json)
        {
            Invitation invitation = null;
            try { invitation = JsonUtility.FromJson<Invitation>(json); }
            catch (ArgumentException) { }
            if (invitation == null || invitation.type != InvitationType || invitation.port == 0)
            {
                notice = "Not a valid LIBERA FX connection invitation.";
                return false;
            }
            endpoint = "wss://" + invitation.host + ":" + invitation.port.ToString(CultureInfo.InvariantCulture) + "/preview?protocol=3";
            accessToken = invitation.accessToken;
            certificateFingerprint = invitation.certificateFingerprint;
            return true;
        }

        private void ConnectFields()
        {
            if (!Uri.TryCreate(endpoint, UriKind.Absolute, out var uri) || uri.Scheme != "wss" || uri.PathAndQuery != "/preview?protocol=3")
            {
                notice = "Supply the protocol-3 WSS endpoint, preview token, and 64-character SHA-256 fingerprint.";
                return;
            }
            Connect(JsonUtility.ToJson(new Invitation
            {
                host = uri.Host, port = uri.Port, accessToken = accessToken, certificateFingerprint = certificateFingerprint
            }), showLivePreview);
        }

        internal string Endpoint => endpoint;
        internal string Fingerprint => certificateFingerprint;

        internal bool IsConnected => live?.CurrentState == LiberaFxLivePreview.State.Connected;
        internal bool IsConnecting => live?.CurrentState == LiberaFxLivePreview.State.Connecting;

        /// <summary>The reply to a question of LIBERA FX about this project, or null for one that is not known here.</summary>
        private static string Answer(string question)
        {
            UnityResourceIdentityRequest request;
            try { request = JsonUtility.FromJson<UnityResourceIdentityRequest>(question); }
            catch (ArgumentException) { return null; }
            var type = request?.type ?? "";
            if (!type.StartsWith("resource_identity_", StringComparison.Ordinal) &&
                !LiberaFx.UnityIntegration.Editor.LiberaFxUnityAssetBrowser.CanHandle(type)) return null;
            try { return LiberaFxUnityResourceIdentityAdapter.ProcessRequest(question); }
            catch (Exception error)
            {
                Debug.LogException(error);
                var operation = type switch
                {
                    "resource_identity_project" => request.operation,
                    "resource_identity_probe" => "probe",
                    "resource_identity_schema" => "schema",
                    "resource_identity_deliver" => "deliver",
                    _ => "invalid"
                };
                return JsonUtility.ToJson(new UnityResourceIdentityReply
                {
                    requestId = request.requestId, operation = operation, status = "QueryFailure",
                    detail = "Unity Editor resource identity request failed."
                });
            }
        }

        private void OnDisable() => End();
    }
}
#endif
