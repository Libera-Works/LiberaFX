#if UNITY_5_3_OR_NEWER
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Package-backed Unity component instances. Core's Live Game session (liberafx/Live.h) keeps the
    /// slots, requests and completions; this class only makes, ends and counts the playbacks (#139).
    /// Construct/pump/list/close on main thread; Submit/TakeCompletion on workers.
    /// Keep this object alive until producers have joined and completions drained.
    /// </summary>
    public sealed class LiberaFxLiveGameSession : IDisposable
    {
        public sealed class Completion
        {
            public SessionRequestId Request;
            public SessionInstanceId Instance;
            public NativeResult Result;
            public string Error;
        }
        public sealed class LiveInstance
        {
            public SessionInstanceId Id;
            public string Label;
            public bool Finished;
            public int RenderScopes;
        }
        private sealed class Playback
        {
            public GameObject Owner;
            public LiberaFxEffectAsset Asset;
            public LiberaFxEffect Component;
            public void Release()
            {
                if (Component) Component.Stop();
                if (Owner) { Owner.SetActive(false); Destroy(Owner); }
                if (Asset) Destroy(Asset);
            }
        }

        public const int MaximumPackageBytes = 16 * 1024 * 1024;
        public SessionId Id { get; }
        internal IntPtr Handle => handle;
        /// <summary>#141: the engine's answer to an asset override's engine asset check (what Core asks).</summary>
        internal bool HasAsset(uint kind, string identity)
        {
            var text = Encoding.UTF8.GetBytes(identity ?? string.Empty);
            var pinned = GCHandle.Alloc(text, GCHandleType.Pinned);
            try { return HasAssetCallback(GCHandle.ToIntPtr(self), kind, pinned.AddrOfPinnedObject(), (ulong)text.LongLength) != 0; }
            finally { pinned.Free(); }
        }
        internal static int EngineTableSize => Marshal.SizeOf<NativeEngine>();
        internal static int EngineHasAssetOffset => (int)Marshal.OffsetOf<NativeEngine>(nameof(NativeEngine.HasAsset));

        private readonly Transform parent;
        private readonly LiberaFxUnityBindingAsset bindings;
        private readonly int ownerThread = Thread.CurrentThread.ManagedThreadId;
        private readonly Dictionary<ulong, Playback> playbacks = new Dictionary<ulong, Playback>();
        private ulong nextPlayback;
        private IntPtr handle;
        private GCHandle self;

        public LiberaFxLiveGameSession(bool developmentOptIn, Transform parent,
            LiberaFxUnityBindingAsset bindings, int instanceCapacity = 32, int requestCapacity = 64,
            long maxOwnedBytes = 64 * 1024 * 1024)
        {
            UnityInstanceSession.RequireMainThread();
            if (!developmentOptIn || !(Application.isEditor || Debug.isDebugBuild))
                throw new InvalidOperationException("Live game sessions require development build and explicit opt-in.");
            // Accessing parent here is intentional: construction is an engine-thread operation.
            if (!parent || !parent.gameObject.activeInHierarchy)
                throw new ArgumentException("Supply an active, isolated game owner.");
            if (instanceCapacity < 1 || requestCapacity < 1 || maxOwnedBytes < MaximumPackageBytes)
                throw new ArgumentOutOfRangeException(nameof(instanceCapacity));
            this.parent = parent;
            this.bindings = bindings;
            self = GCHandle.Alloc(this, GCHandleType.Weak);
            var limits = new NativeLimits { StructSize = (uint)Marshal.SizeOf<NativeLimits>(),
                InstanceCapacity = (uint)instanceCapacity, RequestCapacity = (uint)requestCapacity,
                MaxOwnedBytes = (ulong)maxOwnedBytes };
            var engine = new NativeEngine { StructSize = (uint)Marshal.SizeOf<NativeEngine>(), User = GCHandle.ToIntPtr(self),
                Create = CreateDelegate, Commit = CommitDelegate, Finish = FinishDelegate, Finished = FinishedDelegate,
                RenderCount = RenderCountDelegate, ClearDebugDraw = ClearDebugDrawDelegate, Release = ReleaseDelegate,
                Ready = ReadyDelegate, HasAsset = HasAssetDelegate };
            var created = libera_live_game_create(ref limits, ref engine, out handle);
            if (created != NativeResult.Ok)
            {
                self.Free();
                throw new ArgumentOutOfRangeException(nameof(instanceCapacity), "Live game session limits: " + created);
            }
            libera_live_game_session_id(handle, out var high, out var low);
            Id = new SessionId { High = high, Low = low, Incarnation = 1 };
        }
        ~LiberaFxLiveGameSession() => Free();
        /// <summary>Shuts the session down and frees Core's copy; completions are gone afterwards.</summary>
        public void Dispose()
        {
            RequireOwner();
            Free();
            GC.SuppressFinalize(this);
        }
        private void Free()
        {
            var native = Interlocked.Exchange(ref handle, IntPtr.Zero);
            if (native != IntPtr.Zero) libera_live_game_destroy(native);
            if (self.IsAllocated) self.Free();
        }

        public NativeResult SubmitCreate(byte[] package, string label, out SessionRequestId request)
        {
            request = default;
            if (package == null) return NativeResult.InvalidArgument;
            var text = Encoding.UTF8.GetBytes(label ?? string.Empty);
            return Accept(libera_live_game_submit_create(Native(), package, (ulong)package.LongLength, text,
                (ulong)text.LongLength, out var sequence), sequence, out request);
        }
        public NativeResult SubmitReplace(SessionInstanceId target, byte[] package, SessionReplacementPolicy policy,
            out SessionRequestId request)
        {
            request = default;
            if (!Matches(target.Session)) return NativeResult.InvalidHandle;
            if (package == null) return NativeResult.InvalidArgument;
            return Accept(libera_live_game_submit_replace(Native(), Target(target), package, (ulong)package.LongLength,
                policy == SessionReplacementPolicy.Restart ? 1u : 0u, out var sequence), sequence, out request);
        }
        public NativeResult SubmitDestroy(SessionInstanceId target, out SessionRequestId request)
        {
            request = default;
            if (!Matches(target.Session)) return NativeResult.InvalidHandle;
            return Accept(libera_live_game_submit_destroy(Native(), Target(target), out var sequence), sequence, out request);
        }
        public NativeResult SubmitFinish(SessionInstanceId target, out SessionRequestId request, double seconds = -1)
        {
            request = default;
            if (!Matches(target.Session)) return NativeResult.InvalidHandle;
            return Accept(libera_live_game_submit_finish(Native(), Target(target), seconds, out var sequence), sequence,
                out request);
        }
        private NativeResult Accept(NativeResult result, ulong sequence, out SessionRequestId request)
        {
            request = result == NativeResult.Ok ? new SessionRequestId { Session = Id, Sequence = sequence } : default;
            return result;
        }
        public NativeResult TakeCompletion(SessionRequestId request, out Completion completion)
        {
            completion = null;
            if (!Matches(request.Session)) return NativeResult.InvalidHandle;
            var native = new NativeCompletion { StructSize = (uint)Marshal.SizeOf<NativeCompletion>() };
            var error = new byte[1024];
            var result = libera_live_game_take_completion(Native(), request.Sequence, ref native, error,
                (ulong)error.Length, out var errorBytes);
            if (result != NativeResult.Ok) return result;
            completion = new Completion { Request = request, Result = native.Result,
                Instance = Instance(native.Instance),
                Error = errorBytes == 0 ? null : Encoding.UTF8.GetString(error, 0, (int)Math.Min(errorBytes, (ulong)error.Length)) };
            return NativeResult.Ok;
        }
        public NativeResult Process(int limit = 16)
        {
            RequireOwner();
            if (limit < 0) return NativeResult.InvalidArgument;
            return libera_live_game_process(Native(), (uint)limit);
        }
        public LiveInstance[] List()
        {
            RequireOwner();
            var result = new List<LiveInstance>();
            if (libera_live_game_instance_count(Native(), out var count) != NativeResult.Ok) return result.ToArray();
            var label = new byte[256];
            for (var index = 0u; index < count; ++index)
            {
                var live = new NativeInstance { StructSize = (uint)Marshal.SizeOf<NativeInstance>() };
                if (libera_live_game_instance(Native(), index, ref live, label, (ulong)label.Length, out var labelBytes) !=
                    NativeResult.Ok) continue;
                result.Add(new LiveInstance { Id = Instance(live.Id), Finished = live.Finished != 0,
                    Label = Encoding.UTF8.GetString(label, 0, (int)Math.Min(labelBytes, (ulong)label.Length)),
                    RenderScopes = (int)live.RenderCount });
            }
            return result.ToArray();
        }
        // Owner-only diagnostic/test hook, never serialize this reference.
        public LiberaFxEffect ResolveComponent(SessionInstanceId id)
        {
            RequireOwner();
            return Find(id)?.Component;
        }
        public NativeResult ClearPreviewDebugDraw(SessionInstanceId target)
        {
            RequireOwner();
            var playback = Find(target); // session + incarnation + exact slot generation
            if (playback == null) return NativeResult.InvalidHandle;
            if (playback.Component) playback.Component.ClearPreviewDebugDraw();
            return NativeResult.Ok;
        }
        /// <summary>Clears every live playback's debug draw; later creates keep it cleared.</summary>
        public NativeResult DisconnectPreviewDebugDraw()
        { RequireOwner(); return libera_live_game_disconnect_debug_draw(Native()); }
        /// <summary>Only later transfers get debug draw; cleared playbacks stay cleared.</summary>
        public NativeResult AttachPreviewDebugDraw()
        { RequireOwner(); return libera_live_game_attach_debug_draw(Native()); }
        /// <summary>Stops accepting creates/replaces. Never converts natural lifetime to force termination.</summary>
        public NativeResult Close()
        { RequireOwner(); return libera_live_game_close(Native()); }
        // Engine owner teardown is EXPLICIT forced destruction. Pending creates
        // become failed completions; workers can still consume them after teardown.
        public NativeResult ShutdownAndForceDestroy()
        {
            RequireOwner();
            return handle == IntPtr.Zero ? NativeResult.Ok : libera_live_game_shutdown(handle); // disposed: already down
        }

        private Playback Find(SessionInstanceId id)
        {
            if (!Matches(id.Session) || libera_live_game_find(Native(), Target(id), out var key) != NativeResult.Ok) return null;
            return playbacks.TryGetValue(key, out var playback) ? playback : null;
        }
        private IntPtr Native()
        {
            var native = handle;
            if (native == IntPtr.Zero) throw new ObjectDisposedException(nameof(LiberaFxLiveGameSession));
            return native;
        }
        private static NativeTarget Target(SessionInstanceId id) => new NativeTarget { Generation = id.Generation, Slot = id.Slot };
        private SessionInstanceId Instance(NativeTarget target) =>
            new SessionInstanceId { Session = Id, Generation = target.Generation, Slot = target.Slot };
        private bool Matches(SessionId id) => id.High == Id.High && id.Low == Id.Low && id.Incarnation == Id.Incarnation;
        private void RequireOwner()
        {
            if (Thread.CurrentThread.ManagedThreadId != ownerThread)
                throw new InvalidOperationException("Live game session SDK operation requires its main-thread owner.");
        }
        private static void Destroy(Object value)
        {
            if (Application.isPlaying) Object.Destroy(value); else Object.DestroyImmediate(value);
        }

        // Engine callbacks: Core calls them on the owner thread from process/pump/shutdown, never under a lock.
        private static LiberaFxLiveGameSession From(IntPtr user) => GCHandle.FromIntPtr(user).Target as LiberaFxLiveGameSession;
        private NativeResult Make(byte[] bytes, bool debugDraw, out ulong key, out string error)
        {
            key = 0;
            error = null;
            var candidate = new Playback();
            try
            {
                candidate.Owner = new GameObject("LIBERA FX Live");
                candidate.Owner.SetActive(false);
                candidate.Owner.transform.SetParent(parent, false);
                candidate.Owner.layer = parent.gameObject.layer; // live instances draw on the endpoint's layer
                candidate.Asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                candidate.Asset.SetPackageBytes(bytes);
                candidate.Component = candidate.Owner.AddComponent<LiberaFxEffect>();
                if (!debugDraw) candidate.Component.ClearPreviewDebugDraw();
                var result = candidate.Component.ConfigureForSession(candidate.Asset, bindings);
                if (result == NativeResult.Ok) result = candidate.Component.Play();
                if (candidate.Component.WaitsForLibraries) result = NativeResult.NotReady; // nobody binds it here
                if (result != NativeResult.Ok)
                {
                    error = candidate.Component.LastError;
                    return result;
                }
                key = ++nextPlayback;
                playbacks.Add(key, candidate);
                candidate = null;
                return NativeResult.Ok;
            }
            finally { candidate?.Release(); }
        }
        [AOT.MonoPInvokeCallback(typeof(CreateFunction))]
        private static NativeResult CreateCallback(IntPtr user, IntPtr bytes, ulong count, uint debugDraw, out ulong playback,
            IntPtr error, ulong errorCapacity)
        {
            playback = 0;
            var message = (string)null;
            var result = NativeResult.InternalError;
            try
            {
                var session = From(user);
                if (session == null || !session.parent) return NativeResult.NotReady;
                var copy = new byte[checked((int)count)];
                Marshal.Copy(bytes, copy, 0, copy.Length);
                result = session.Make(copy, debugDraw != 0, out playback, out message);
            }
            catch (Exception exception) { message = exception.Message; result = NativeResult.InternalError; }
            if (!string.IsNullOrEmpty(message) && error != IntPtr.Zero && errorCapacity > 1)
            {
                var text = Encoding.UTF8.GetBytes(message);
                var length = (int)Math.Min((ulong)text.Length, errorCapacity - 1);
                Marshal.Copy(text, 0, error, length);
                Marshal.WriteByte(error, length, 0);
            }
            return result;
        }
        private static Playback Get(IntPtr user, ulong key) =>
            From(user) is LiberaFxLiveGameSession session && session.playbacks.TryGetValue(key, out var playback) ? playback : null;
        [AOT.MonoPInvokeCallback(typeof(PlaybackAction))]
        private static void CommitCallback(IntPtr user, ulong key)
        {
            try { var playback = Get(user, key); if (playback != null && playback.Owner) playback.Owner.SetActive(true); }
            catch (Exception exception) { Debug.LogException(exception); }
        }
        [AOT.MonoPInvokeCallback(typeof(PlaybackFinish))]
        private static NativeResult FinishCallback(IntPtr user, ulong key, double seconds)
        {
            try { var playback = Get(user, key); return playback != null && playback.Component ? playback.Component.Finish((float)seconds) : NativeResult.InvalidHandle; }
            catch (Exception) { return NativeResult.InternalError; }
        }
        [AOT.MonoPInvokeCallback(typeof(PlaybackValue))]
        private static uint FinishedCallback(IntPtr user, ulong key)
        {
            try { var playback = Get(user, key); return playback == null || !playback.Component || playback.Component.State == LiberaFxEffectState.Finished ? 1u : 0u; }
            catch (Exception) { return 1u; }
        }
        [AOT.MonoPInvokeCallback(typeof(PlaybackValue))]
        private static uint RenderCountCallback(IntPtr user, ulong key)
        {
            try { var playback = Get(user, key); return playback != null && playback.Component ? (uint)Math.Max(0, playback.Component.ActiveRenderScopeCount) : 0u; }
            catch (Exception) { return 0u; }
        }
        [AOT.MonoPInvokeCallback(typeof(PlaybackAction))]
        private static void ClearDebugDrawCallback(IntPtr user, ulong key)
        {
            try { var playback = Get(user, key); if (playback != null && playback.Component) playback.Component.ClearPreviewDebugDraw(); }
            catch (Exception exception) { Debug.LogException(exception); }
        }
        [AOT.MonoPInvokeCallback(typeof(PlaybackAction))]
        private static void ReleaseCallback(IntPtr user, ulong key)
        {
            try
            {
                if (!(From(user) is LiberaFxLiveGameSession session) || !session.playbacks.TryGetValue(key, out var playback)) return;
                session.playbacks.Remove(key);
                playback.Release();
            }
            catch (Exception exception) { Debug.LogException(exception); }
        }
        [AOT.MonoPInvokeCallback(typeof(ReadyFunction))]
        private static uint ReadyCallback(IntPtr user)
        {
            try { return From(user) is LiberaFxLiveGameSession session && session.parent ? 1u : 0u; }
            catch (Exception) { return 0u; }
        }

        // #141: an asset override (editor transfer) is refused when it names an engine asset the game cannot
        // resolve the way its renderers do (LiberaFxAssetOverride.GameHasAsset). kind: LIBERA_ENGINE_ASSET_*.
        [AOT.MonoPInvokeCallback(typeof(HasAssetFunction))]
        private static uint HasAssetCallback(IntPtr user, uint kind, IntPtr utf8, ulong length)
        {
            try
            {
                if (!(From(user) is LiberaFxLiveGameSession session) || (utf8 == IntPtr.Zero && length != 0) ||
                    length > int.MaxValue) return 0u;
                var bytes = new byte[(int)length];
                if (length != 0) Marshal.Copy(utf8, bytes, 0, bytes.Length);
                return LiberaFxAssetOverride.GameHasAsset(kind, Encoding.UTF8.GetString(bytes), session.bindings) ? 1u : 0u;
            }
            catch (Exception exception) { Debug.LogException(exception); return 0u; }
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate NativeResult CreateFunction(IntPtr user, IntPtr bytes, ulong count, uint debugDraw, out ulong playback,
            IntPtr error, ulong errorCapacity);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void PlaybackAction(IntPtr user, ulong playback);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate NativeResult PlaybackFinish(IntPtr user, ulong playback, double seconds);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate uint PlaybackValue(IntPtr user, ulong playback);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate uint ReadyFunction(IntPtr user);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate uint HasAssetFunction(IntPtr user, uint kind, IntPtr utf8, ulong length);
        // Static delegates stay reachable for the whole domain, so Core never calls a collected thunk.
        private static readonly CreateFunction CreateDelegate = CreateCallback;
        private static readonly PlaybackAction CommitDelegate = CommitCallback, ClearDebugDrawDelegate = ClearDebugDrawCallback,
            ReleaseDelegate = ReleaseCallback;
        private static readonly PlaybackFinish FinishDelegate = FinishCallback;
        private static readonly PlaybackValue FinishedDelegate = FinishedCallback, RenderCountDelegate = RenderCountCallback;
        private static readonly ReadyFunction ReadyDelegate = ReadyCallback;
        private static readonly HasAssetFunction HasAssetDelegate = HasAssetCallback;

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct NativeLimits { public uint StructSize, InstanceCapacity, RequestCapacity, Reserved; public ulong MaxOwnedBytes; }
        [StructLayout(LayoutKind.Sequential)]
        private struct NativeEngine
        {
            public uint StructSize, Reserved;
            public IntPtr User;
            public CreateFunction Create;
            public PlaybackAction Commit;
            public PlaybackFinish Finish;
            public PlaybackValue Finished, RenderCount;
            public PlaybackAction ClearDebugDraw, Release;
            public ReadyFunction Ready;
            public HasAssetFunction HasAsset; // #141, appended: structSize covers it
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct NativeTarget { public ulong Generation, Slot; }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct NativeCompletion { public uint StructSize; public NativeResult Result; public NativeTarget Instance; }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct NativeInstance
        {
            public uint StructSize, Finished, RenderCount, Reserved;
            public NativeTarget Id;
            public ulong Playback;
        }

#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_create(ref NativeLimits limits, ref NativeEngine engine, out IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern void libera_live_game_destroy(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_session_id(IntPtr game, out ulong high, out ulong low);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_submit_create(IntPtr game, [In] byte[] bytes, ulong count,
            [In] byte[] label, ulong labelLength, out ulong request);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_submit_replace(IntPtr game, NativeTarget target, [In] byte[] bytes,
            ulong count, uint restart, out ulong request);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_submit_destroy(IntPtr game, NativeTarget target, out ulong request);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_submit_finish(IntPtr game, NativeTarget target, double seconds, out ulong request);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_take_completion(IntPtr game, ulong request, ref NativeCompletion completion,
            [Out] byte[] error, ulong errorCapacity, out ulong errorBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_process(IntPtr game, uint limit);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_instance_count(IntPtr game, out uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_instance(IntPtr game, uint index, ref NativeInstance instance,
            [Out] byte[] label, ulong labelCapacity, out ulong labelBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_find(IntPtr game, NativeTarget target, out ulong playback);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_attach_debug_draw(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_disconnect_debug_draw(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_close(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_shutdown(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_game_endpoint_open(IntPtr game, [In] byte[] root, ulong rootLength,
            [In] byte[] engine, ulong engineLength, uint processId);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_game_endpoint_pump(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_live_game_endpoint_close(IntPtr game);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_live_game_endpoint_text(IntPtr game, uint which, [Out] byte[] destination,
            ulong capacity, out ulong byteCount);
        internal string EndpointText(uint which)
        {
            if (handle == IntPtr.Zero || libera_live_game_endpoint_text(handle, which, null, 0, out var count) == NativeResult.InvalidHandle)
                return string.Empty;
            if (count == 0) return string.Empty;
            var bytes = new byte[count];
            return libera_live_game_endpoint_text(handle, which, bytes, count, out count) == NativeResult.Ok
                ? Encoding.UTF8.GetString(bytes, 0, (int)count) : string.Empty;
        }
    }
}
#endif
