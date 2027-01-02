#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>A live preview without a socket: the test plays the LIBERA FX editor. Everything else is real, Core's library included.</summary>
    internal sealed class LiberaFxTestPreviewLink : IDisposable
    {
        // The SHA-256 of "abc", which is all of this certificate.
        internal const string Fingerprint = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        internal static readonly byte[] Certificate = Encoding.ASCII.GetBytes("abc");
        internal static readonly string Token = string.Concat(Enumerable.Repeat("0123456789abcdef", 4));

        internal readonly LiberaFxUnityWssPreview Preview; // null with a stand-in
        internal readonly LiberaFxLivePreview Live;
        internal readonly List<string> Sent = new List<string>(); // by the library, since the last Feed
        internal string Address;
        internal ulong SocketId;
        private readonly ILiberaFxPreviewEffect effect;

        /// <summary>A connected preview; its greeting is in Sent.</summary>
        internal LiberaFxTestPreviewLink(ILiberaFxPreviewEffect standIn = null)
        {
            effect = standIn ?? (Preview = new LiberaFxUnityWssPreview());
            Live = new LiberaFxLivePreview(effect, null, _ => new Socket(this));
            if (!Live.Connect(Invitation()) || Live.CheckCertificate(SocketId, Certificate) != Token || !Live.SocketOpened(SocketId))
                throw new InvalidOperationException("The preview of the test did not connect: " + Live.StatusText);
            Live.Tick(0);
        }

        internal static string Invitation(string fingerprint = Fingerprint, int port = 8766) =>
            "{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\",\"port\":" + port + ",\"accessToken\":\"" + Token +
            "\",\"certificateFingerprint\":\"" + fingerprint + "\"}";

        /// <summary>These messages come in, and one update passes. False when nothing plays or the connection ended.</summary>
        internal bool Feed(params byte[][] messages)
        {
            Sent.Clear();
            foreach (var message in messages)
                for (var from = 0; from < message.Length; from += LiberaFxLivePreview.MaximumMessage)
                {
                    var size = Math.Min(LiberaFxLivePreview.MaximumMessage, message.Length - from);
                    var part = new byte[size];
                    Buffer.BlockCopy(message, from, part, 0, size);
                    if (Live.SocketReceived(SocketId, part, size, false) != NativeResult.Ok) return false;
                }
            Live.Tick(0);
            return effect.Error == null && Live.CurrentState == LiberaFxLivePreview.State.Connected;
        }

        internal bool AskedForPackage => Sent.Contains("{\"type\":\"resync\"}");
        internal bool Acknowledged(ulong sequence) =>
            Sent.Contains("{\"type\":\"package_preview_ack\",\"programSequence\":" + sequence + "}");

        /// <summary>The message that LIBERA FX gets for this, or null when there is nothing to say.</summary>
        internal static string Message(LiberaFxPreviewStatistics statistics, ulong sequence)
        {
            using (var link = new LiberaFxTestPreviewLink(new StandIn { Statistics = statistics }))
            {
                if (!link.Feed(LiberaFxWssPreviewVerification.Program(sequence, new byte[] { 1 })))
                    throw new InvalidOperationException("The stand-in took no package: " + link.Live.StatusText);
                return link.Sent.Find(text => text.StartsWith("{\"type\":\"statistics\"", StringComparison.Ordinal));
            }
        }

        public void Dispose()
        {
            Live.Dispose();
            Preview?.Dispose();
        }

        /// <summary>Takes any package and plays none.</summary>
        internal sealed class StandIn : ILiberaFxPreviewEffect
        {
            internal readonly List<string> Signals = new List<string>();
            public string Error => null;
            public LiberaFxPreviewStatistics Statistics { get; set; } = new LiberaFxPreviewStatistics();
            public bool AcceptPackage(byte[] payload, bool playing, double timeSeconds) => true;
            public void SetPlayback(bool playing, double timeSeconds) { }
            public NativeResult ApplyParameters(byte[] json) => NativeResult.Ok;
            public void SetInstances(Matrix4x4[] matrices) { }
            public void SetQuality(int tier) { }
            public void SetLodDistance(double metres) { }
            public void SendSignal(string nodeId) => Signals.Add(nodeId);
            public void Reset() { }
            public void End() { }
            public void Tick() { }
            public bool TakeStopped() => false;
        }

        /// <summary>Records what the library asks a socket for.</summary>
        internal sealed class Socket : ILiberaFxPreviewSocket
        {
            private readonly LiberaFxTestPreviewLink link;
            internal Socket(LiberaFxTestPreviewLink link) => this.link = link;

            public void Open(ulong socket, string host, int port, string path)
            {
                link.SocketId = socket;
                link.Address = host + ":" + port + path;
            }

            public bool Send(ulong socket, byte[] text)
            {
                link.Sent.Add(Encoding.UTF8.GetString(text));
                return true;
            }

            public bool HasRoom => true;
            public void Close(ulong socket) { }
            public void Dispose() { }
        }
    }
}
#endif
