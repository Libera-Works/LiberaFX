#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;
using Api = LiberaFx.Unity.LiberaFxLivePreviewNative;

namespace LiberaFx.Unity
{
    /// <summary>The WebSocket of a live preview. Calls come on the main thread; none of them waits.</summary>
    internal interface ILiberaFxPreviewSocket : IDisposable
    {
        void Open(ulong socket, string host, int port, string path);
        bool Send(ulong socket, byte[] text);
        /// <summary>False while much still waits to be sent.</summary>
        bool HasRoom { get; }
        void Close(ulong socket);
    }

    /// <summary>The effect of a live preview: what the library says is done here. Calls come on the main thread.</summary>
    internal interface ILiberaFxPreviewEffect
    {
        /// <summary>Why nothing plays, or null.</summary>
        string Error { get; }
        LiberaFxPreviewStatistics Statistics { get; }
        /// <summary>Replaces the effect and plays it from the start to this time. False: Error says why not.</summary>
        bool AcceptPackage(byte[] payload, bool playing, double timeSeconds);
        void SetPlayback(bool playing, double timeSeconds);
        /// <summary>Anything but Ok: the library asks for the whole package, which has the new values too.</summary>
        NativeResult ApplyParameters(byte[] json);
        void SetInstances(Matrix4x4[] matrices);
        /// <summary>-1: as the project chooses.</summary>
        void SetQuality(int tier);
        /// <summary>Metres for every camera; -1: each camera's own.</summary>
        void SetLodDistance(double metres);
        void SendSignal(string nodeId);
        /// <summary>The author opened another effect.</summary>
        void Reset();
        /// <summary>The connection is over: nothing of the preview stays.</summary>
        void End();
        void Tick();
        /// <summary>True once after an error ended the effect while it played: its report must not wait.</summary>
        bool TakeStopped();
    }

    /// <summary>
    /// One live preview through Core's library (liberafx/LivePreview.h, #574): it finds and checks the editor, connects, keeps
    /// the order of the messages and connects again. The socket and the effect are Unity's. Main thread, except where it says so.
    /// </summary>
    internal sealed unsafe class LiberaFxLivePreview : IDisposable
    {
        internal const int MaximumMessage = LiberaLivePreviewNative.LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE;
        internal const int MaximumText = 1024 * 1024; // what LIBERA FX takes from an engine

        internal enum State { Disconnected, Searching, Choose, Connecting, Connected, Reconnecting }

        internal enum Problem
        {
            None, NoEditor, TooManyEditors, NoDiscovery, BadTestPipe, BadInvitation, OtherComputer, WrongCertificate,
            CouldNotConnect, ConnectionLost, BadMessage
        }

        private static readonly string[] problems =
        {
            "Disconnected",
            "No LIBERA FX found. Start LIBERA FX on this PC, then connect, or use Advanced > Paste Connection.",
            "Too many LIBERA FX editors. Use Advanced > Paste Connection.",
            "Local discovery is available on Windows. Use Advanced > Paste Connection.",
            "Invalid local discovery pipe override.",
            "Not a valid LIBERA FX connection invitation. Copy it again in LIBERA FX > Preview Connections.",
            "The invitation is for another computer.",
            "The certificate is not the one of the invited editor.",
            "Could not connect to LIBERA FX. Check that it runs and that its address and port are right.",
            "Preview connection closed.",
            "LIBERA FX sent something this version does not know. Use matching builds."
        };

        // The library keeps the function pointers, so the delegates stay.
        private static readonly NativeLivePreviewEngineOpen open = OnOpen;
        private static readonly NativeLivePreviewEngineSend send = OnSend;
        private static readonly NativeLivePreviewEngineClose close = OnClose;
        private static readonly NativeLivePreviewEngineAcceptPackage acceptPackage = OnPackage;
        private static readonly NativeLivePreviewEngineSetPlayback setPlayback = OnPlayback;
        private static readonly NativeLivePreviewEngineApplyParameters applyParameters = OnParameters;
        private static readonly NativeLivePreviewEngineReset reset = OnReset;
        private static readonly NativeLivePreviewEngineEnded ended = OnEnded;
        private static readonly NativeLivePreviewEngineSetInstances setInstances = OnInstances;
        private static readonly NativeLivePreviewEngineSetQuality setQuality = OnQuality;
        private static readonly NativeLivePreviewEngineSetLodDistance setLodDistance = OnLodDistance;
        private static readonly NativeLivePreviewEngineSendSignals sendSignals = OnSignals;
        private static readonly NativeLivePreviewEngineCompileError compileError = OnCompileError;
        private static readonly NativeLivePreviewEngineReadStatistics readStatistics = OnStatistics;
        private static readonly NativeLivePreviewEngineAnswerRequest answerRequest = OnRequest;

        private readonly object gate = new object(); // the handle, for the threads of the socket
        private readonly LiberaFxNativeMemory statistics = new LiberaFxNativeMemory();
        private readonly ILiberaFxPreviewEffect preview;
        private readonly ILiberaFxPreviewSocket socket;
        private readonly Func<string, string> answer;
        private IntPtr handle;
        private GCHandle self;
        private string effectMessage; // what the author has to know about the effect

        /// <summary>preview: null for a connection that only answers questions. answer: the reply to one, or null.</summary>
        internal LiberaFxLivePreview(ILiberaFxPreviewEffect preview, Func<string, string> answer,
            Func<LiberaFxLivePreview, ILiberaFxPreviewSocket> createSocket = null)
        {
            this.preview = preview;
            this.answer = answer;
            self = GCHandle.Alloc(this);
            try
            {
                using (var memory = new LiberaFxNativeMemory())
                {
                    var capabilities = preview != null ? new[] { "assets", "resourceIdentity", "previewPictureSequence", "statistics" }
                        : new[] { "assets", "resourceIdentity", "previewPictureSequence" };
                    var settings = new NativeLivePreviewSettings
                    {
                        structSize = (uint)sizeof(NativeLivePreviewSettings), engine = memory.Text("Unity"),
                        previewCapability = memory.Text(preview != null ? "unityPackagePreview" : null),
                        capabilities = memory.Texts(capabilities), capabilityCount = (uint)capabilities.Length,
                        viewerName = memory.Text("Unity Editor"),
                        renderer = memory.Text(LiberaFxGraphics.RendererId())
                    };
                    var engine = new NativeLivePreviewEngine
                    {
                        structSize = (uint)sizeof(NativeLivePreviewEngine), user = GCHandle.ToIntPtr(self),
                        open = Pointer(open), send = Pointer(send), close = Pointer(close), acceptPackage = Pointer(acceptPackage),
                        setPlayback = Pointer(setPlayback), applyParameters = Pointer(applyParameters), reset = Pointer(reset),
                        ended = Pointer(ended), setInstances = Pointer(setInstances), setQuality = Pointer(setQuality),
                        setLodDistance = Pointer(setLodDistance), sendSignals = Pointer(sendSignals),
                        compileError = Pointer(compileError), readStatistics = Pointer(readStatistics),
                        answerRequest = Pointer(answerRequest)
                    };
                    var result = LiberaLivePreviewNative.libera_live_preview_create(&settings, &engine, out handle);
                    if (result != NativeResult.Ok) throw new InvalidOperationException("Could not create the live preview: " + result);
                }
                socket = createSocket != null ? createSocket(this) : new LiberaFxPreviewSocket(this);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        private static IntPtr Pointer<T>(T callback) where T : Delegate => Marshal.GetFunctionPointerForDelegate(callback);

        // ---- What the window asks for ----

        /// <summary>Looks for the editors of this PC; with one it connects. testPipe is for tests.</summary>
        internal void Discover(string testPipe)
        {
            effectMessage = null;
            using (var memory = new LiberaFxNativeMemory())
                LiberaLivePreviewNative.libera_live_preview_discover(handle, string.IsNullOrEmpty(testPipe) ? null : memory.Text(testPipe));
        }

        /// <summary>The found editors while the state is Choose: the process (0 for a pipe of a test) and the pipe for Select.</summary>
        internal List<(uint process, string pipe)> Candidates
        {
            get
            {
                var found = new List<(uint, string)>();
                var count = Status.candidateCount;
                for (var index = 0u; index < count; ++index)
                {
                    var candidate = new NativeLivePreviewCandidate { structSize = (uint)sizeof(NativeLivePreviewCandidate) };
                    if (LiberaLivePreviewNative.libera_live_preview_candidate(handle, index, ref candidate) == NativeResult.Ok)
                        found.Add((candidate.processId, Api.Text(candidate.pipeName)));
                }
                return found;
            }
        }

        internal bool Select(string pipe)
        {
            using (var memory = new LiberaFxNativeMemory())
                return LiberaLivePreviewNative.libera_live_preview_select(handle, memory.Text(pipe)) == NativeResult.Ok;
        }

        internal bool Connect(string invitation)
        {
            effectMessage = null;
            var bytes = Encoding.UTF8.GetBytes(invitation ?? "");
            using (var memory = new LiberaFxNativeMemory())
                return LiberaLivePreviewNative.libera_live_preview_connect_invitation(handle, memory.Text(invitation ?? ""), (ulong)bytes.Length, null) ==
                    NativeResult.Ok;
        }

        internal void Disconnect() => LiberaLivePreviewNative.libera_live_preview_disconnect(handle);

        /// <summary>Every editor update: the messages that came, then the effect goes on.</summary>
        internal void Tick(double seconds)
        {
            LiberaLivePreviewNative.libera_live_preview_tick(handle, Math.Max(0, seconds));
            if (preview == null) return;
            preview.Tick();
            if (preview.TakeStopped()) LiberaLivePreviewNative.libera_live_preview_effect_stopped(handle);
        }

        internal NativeLivePreviewStatus Status
        {
            get
            {
                var status = new NativeLivePreviewStatus { structSize = (uint)sizeof(NativeLivePreviewStatus) };
                LiberaLivePreviewNative.libera_live_preview_status(handle, ref status);
                return status;
            }
        }

        internal State CurrentState => (State)Status.state;
        internal Problem LastProblem => (Problem)Status.problem;

        /// <summary>One line for the user.</summary>
        internal string StatusText
        {
            get
            {
                var status = Status;
                switch ((State)status.state)
                {
                    case State.Searching: return "Finding LIBERA FX on this PC…";
                    case State.Choose: return "Several LIBERA FX editors found. Pick one.";
                    case State.Connecting: return "Connecting…";
                    case State.Reconnecting:
                        return "Connection lost. Connecting again (" + status.attempt + " of " + status.attemptCount + ")…";
                    case State.Connected:
                        return preview?.Error ?? effectMessage ?? (status.programSequence != 0
                            ? "Connected · the effect plays in the Scene view."
                            : "Connected · Unity project identity and exact resource queries are available.");
                    default: return status.problem < problems.Length ? problems[status.problem] : problems[0];
                }
            }
        }

        public void Dispose()
        {
            var ending = handle;
            if (ending != IntPtr.Zero)
            {
                LiberaLivePreviewNative.libera_live_preview_disconnect(ending); // the socket closes and the effect goes, while everything is there
                lock (gate) handle = IntPtr.Zero;               // from here on no thread of the socket gets in
                LiberaLivePreviewNative.libera_live_preview_destroy(ending);
            }
            socket?.Dispose();
            statistics.Dispose();
            if (self.IsAllocated) self.Free();
        }

        // ---- What the socket reports, from any thread ----

        /// <summary>During the TLS handshake: the access token when this is the certificate (DER) of the invited editor, else null.</summary>
        internal string CheckCertificate(ulong id, byte[] certificate)
        {
            if (certificate == null) return null;
            var token = stackalloc byte[Api.TokenSize];
            fixed (byte* bytes = certificate)
                lock (gate)
                    return handle != IntPtr.Zero && LiberaLivePreviewNative.libera_live_preview_check_certificate(handle, id, bytes,
                        (ulong)certificate.Length, token) == NativeResult.Ok ? Api.Text(token) : null;
        }

        internal bool SocketOpened(ulong id)
        {
            lock (gate) return handle != IntPtr.Zero && LiberaLivePreviewNative.libera_live_preview_socket_opened(handle, id) == NativeResult.Ok;
        }

        /// <summary>One whole message. Busy: give the same one again later.</summary>
        internal NativeResult SocketReceived(ulong id, byte[] message, int length, bool isText)
        {
            fixed (byte* bytes = message)
                lock (gate)
                    return handle == IntPtr.Zero ? NativeResult.InvalidHandle
                        : LiberaLivePreviewNative.libera_live_preview_socket_received(handle, id, bytes, (ulong)length, isText ? 1u : 0u);
        }

        internal void SocketClosed(ulong id)
        {
            lock (gate)
                if (handle != IntPtr.Zero) LiberaLivePreviewNative.libera_live_preview_socket_closed(handle, id);
        }

        // ---- What the library asks for. No exception goes back through it. ----

        private static NativeResult Run(IntPtr user, Func<LiberaFxLivePreview, NativeResult> call)
        {
            try { return call((LiberaFxLivePreview)GCHandle.FromIntPtr(user).Target); }
            catch (Exception error)
            {
                Debug.LogException(error);
                return NativeResult.InternalError;
            }
        }

        private static NativeResult RunPreview(IntPtr user, Func<ILiberaFxPreviewEffect, NativeResult> call) =>
            Run(user, item => item.preview != null ? call(item.preview) : NativeResult.Ok);

        private static void RunPreview(IntPtr user, Action<ILiberaFxPreviewEffect> call) => Run(user, item =>
        {
            if (item.preview != null) call(item.preview);
            return NativeResult.Ok;
        });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineOpen))]
        private static NativeResult OnOpen(IntPtr user, ulong id, byte* host, uint port, byte* path, byte* certificatePem) => Run(user, item =>
        {
            item.socket.Open(id, Api.Text(host), (int)port, Api.Text(path));
            return NativeResult.Ok;
        });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineSend))]
        private static NativeResult OnSend(IntPtr user, ulong id, byte* text, ulong length) => Run(user, item =>
            item.socket.Send(id, Api.Bytes(text, length)) ? NativeResult.Ok : NativeResult.NotReady);

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineClose))]
        private static void OnClose(IntPtr user, ulong id) => Run(user, item =>
        {
            item.socket.Close(id);
            return NativeResult.Ok;
        });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineAcceptPackage))]
        private static NativeResult OnPackage(IntPtr user, byte* bytes, ulong byteCount, uint playing, double playbackRate,
            double timeSeconds, byte* error, ulong errorCapacity) => Run(user, item =>
        {
            item.effectMessage = null;
            if (item.preview == null || item.preview.AcceptPackage(Api.Bytes(bytes, byteCount), playing != 0, timeSeconds))
                return NativeResult.Ok;
            var message = Encoding.UTF8.GetBytes(item.preview.Error ?? "");
            for (var index = 0; index < message.Length && (ulong)index + 1 < errorCapacity; ++index) error[index] = message[index];
            return NativeResult.NotReady; // the library zeroed error, so it ends with a NUL
        });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineSetPlayback))]
        private static NativeResult OnPlayback(IntPtr user, uint playing, double playbackRate, double timeSeconds) =>
            RunPreview(user, item =>
            {
                item.SetPlayback(playing != 0, timeSeconds);
                return NativeResult.Ok;
            });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineApplyParameters))]
        private static NativeResult OnParameters(IntPtr user, byte* json, ulong length) =>
            RunPreview(user, item => item.ApplyParameters(Api.Bytes(json, length)));

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineReset))]
        private static void OnReset(IntPtr user) => RunPreview(user, item => item.Reset());

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineEnded))]
        private static void OnEnded(IntPtr user) => RunPreview(user, item => item.End());

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineSetInstances))]
        private static NativeResult OnInstances(IntPtr user, double* matrices, uint count) => RunPreview(user, item =>
        {
            var placed = new Matrix4x4[count];
            for (var index = 0; index < placed.Length; ++index)
                for (var lane = 0; lane < 16; ++lane)
                    placed[index][lane / 4, lane % 4] = (float)matrices[index * 16 + lane];
            item.SetInstances(placed);
            return NativeResult.Ok;
        });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineSetQuality))]
        private static void OnQuality(IntPtr user, int tier) => RunPreview(user, item => item.SetQuality(tier));

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineSetLodDistance))]
        private static void OnLodDistance(IntPtr user, double metres) =>
            RunPreview(user, item => item.SetLodDistance(metres));

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineSendSignals))]
        private static void OnSignals(IntPtr user, byte* nodeIds, uint count, double timeSeconds) => RunPreview(user, item =>
        {
            for (var index = 0u; index < count; ++index) item.SendSignal(Api.NodeId(nodeIds + index * 16));
        });

        // The last package keeps playing.
        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineCompileError))]
        private static void OnCompileError(IntPtr user, byte* text, ulong length) => Run(user, item =>
        {
            item.effectMessage = Api.Text(text, length);
            return NativeResult.Ok;
        });

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineAnswerRequest))]
        private static void OnRequest(IntPtr user, byte* json, ulong length) => Run(user, item =>
        {
            var reply = item.answer?.Invoke(Api.Text(json, length));
            return string.IsNullOrEmpty(reply) ? NativeResult.Ok : item.Send(reply);
        });

        internal bool HasRoom => socket.HasRoom;

        /// <summary>A message about a question of the editor. One that is too long is left out.</summary>
        internal NativeResult Send(string message)
        {
            var bytes = Encoding.UTF8.GetBytes(message);
            if (bytes.Length > MaximumText)
            {
                Debug.LogWarning("LIBERA FX: an answer about this project is too long for the connection (" + bytes.Length + " bytes).");
                return NativeResult.Ok;
            }
            fixed (byte* text = bytes) return LiberaLivePreviewNative.libera_live_preview_send(handle, text, (ulong)bytes.Length);
        }

        [AOT.MonoPInvokeCallback(typeof(NativeLivePreviewEngineReadStatistics))]
        private static void OnStatistics(IntPtr user, ref NativeLivePreviewStatistics statistics)
        {
            fixed (NativeLivePreviewStatistics* place = &statistics)
            {
                var target = place;
                Run(user, item =>
                {
                    var read = item.preview?.Statistics;
                    if (read != null) read.Write(item.statistics, target);
                    return NativeResult.Ok;
                });
            }
        }
    }
}
#endif
