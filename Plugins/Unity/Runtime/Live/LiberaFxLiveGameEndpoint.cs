using System;
using System.Diagnostics;
using System.IO;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Explicit local-only isolated spool, NOT the editor preview/TLS endpoint.
    /// No socket, discovery broadcast, token/credential, upload, or arbitrary path
    /// in a command. The caller provisions a private same-user session directory.
    /// Core's Live Game endpoint (liberafx/Live.h) speaks the spool protocol (#139).
    /// Its assembly is in the editor and in Development Builds only: put a script that names this class below
    /// #if UNITY_EDITOR || DEVELOPMENT_BUILD. In other builds Unity warns that the script of the component is missing, and goes on.
    /// </summary>
    public sealed class LiberaFxLiveGameEndpoint : MonoBehaviour
    {
        [SerializeField] private bool developmentOptIn;
        [SerializeField] private LiberaFxUnityBindingAsset engineBindings;
        [SerializeField] private string isolatedSessionRoot;
        public LiberaFxLiveGameSession Session { get; private set; }
        public string EndpointDirectory { get; private set; }
        public string LastError { get; private set; }
        // The spool's JSON shapes, for tools and tests that speak the protocol from C#.
        [Serializable] public sealed class Command
        {
            public int protocol = 1;
            public string session, sequence, operation, target, packageBase64, label, policy, debugOwner;
            public string asset; // #141 asset-revoke: the asset GUID text
        }
        // #141: one transferred asset override the game holds (every response lists them).
        [Serializable] public sealed class AssetOverride
        {
            public string asset, label;
            public long bytes, revision;
        }
        [Serializable] public sealed class Instance
        {
            public string target, label;
            public bool finished;
            public int renderCount;
        }
        [Serializable] public sealed class Response
        {
            public int protocol = 1;
            public string session, sequence, result, error, target;
            public Instance[] instances;
            public string asset; // #141: the asset an accepted asset-override or asset-revoke names
            public AssetOverride[] overrides;
        }

        // Explicit setup for NEW inactive isolated test owner only.
        public void Configure(bool optIn, string privateSessionRoot, LiberaFxUnityBindingAsset bindings)
        {
            UnityInstanceSession.RequireMainThread();
            if (Session != null || gameObject.activeInHierarchy) throw new InvalidOperationException("Configure an inactive endpoint.");
            developmentOptIn = optIn;
            isolatedSessionRoot = privateSessionRoot;
            engineBindings = bindings;
        }
        private unsafe void OnEnable()
        {
            if (!developmentOptIn) return;
            try
            {
                if (string.IsNullOrEmpty(isolatedSessionRoot) || !Path.IsPathRooted(isolatedSessionRoot) ||
                    !Directory.Exists(isolatedSessionRoot) ||
                    (File.GetAttributes(isolatedSessionRoot) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidOperationException("Supply an existing private absolute isolated session root (not a project or link).");
                Session = new LiberaFxLiveGameSession(true, transform, engineBindings);
                var root = Encoding.UTF8.GetBytes(isolatedSessionRoot);
                var engine = Encoding.UTF8.GetBytes("Unity");
                NativeResult opened;
                fixed (byte* path = root, name = engine)
                    opened = LiberaNative.libera_live_game_endpoint_open(Session.Handle, path, (ulong)root.Length,
                        name, (ulong)engine.Length, (uint)Process.GetCurrentProcess().Id);
                EndpointDirectory = Session.EndpointText(0);
                if (opened != NativeResult.Ok) throw new InvalidOperationException(Session.EndpointText(1));
                // #141: transferred asset overrides outlive this endpoint; the marker shows them until the game exits.
                LiberaFxAssetOverride.StartMarker();
            }
            catch (Exception error) { LastError = error.Message; Teardown(); }
        }
        private void Update() => Pump();
        public void Pump()
        {
            if (Session == null) return;
            LiberaNative.libera_live_game_endpoint_pump(Session.Handle);
            LastError = Session.EndpointText(1);
        }
        private void OnDisable() => Teardown(); // explicit endpoint owner teardown
        private void Teardown()
        {
            if (Session == null) return;
            LiberaNative.libera_live_game_endpoint_close(Session.Handle);
            Session.ShutdownAndForceDestroy();
            Session.Dispose();
            Session = null;
        }
    }
}
