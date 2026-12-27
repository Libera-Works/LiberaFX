using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Runs after ordinary LateUpdate has copied camera/pose inputs. One executor
    // for all components, never Task.Run or a native worker pool per component.
    [DefaultExecutionOrder(32000)]
    internal sealed unsafe partial class LiberaFxSharedSimulation : MonoBehaviour
    {
        private const int MaximumEffects = 1024;
        // #109: the platform profile's maxEffects (at the profile's default tier), capped at the reserved 1024.
        private static uint ProfiledMaximumEffects => (uint)Math.Min((ulong)MaximumEffects, LiberaFxRuntimeProfile.Limit(
            LiberaFxRuntimeProfile.MaxEffects, LiberaFxRuntimeProfile.Tier(default), (ulong)MaximumEffects));
        private struct Pending
        {
            internal LiberaFxEffect component;
            internal NativeSpawnableHost host;
            internal double time, delta;
        }
        private static LiberaFxSharedSimulation instance;
        // Core's prepared playback cache: keyed by the package bytes and host options; acquired hosts keep their pool.
        private ulong preparedCache;
        private static readonly Action ReturnedToPreparedPool = () => { };
        private readonly Pending[] pending = new Pending[MaximumEffects], ready = new Pending[MaximumEffects];
        private readonly SharedEffectFrame[] frames = new SharedEffectFrame[MaximumEffects];
        private int count;
        private ulong world, globals;
        private bool running;
        private bool windLeft; // #562: an effect advanced, or its lingering wind is still there
        // World Field glue: the effects' host coordinates. #162: the first effect that joins the world sets it (Adopt,
        // before its first frame), so Field Sources and queries never use a default basis; each tick then takes it
        // from the first host that advances.
        private CoordinateBasis basis = CoordinateBasis.Unity;
        private bool hasBasis;
        private bool mixedBasisWarned; // #162: one world = one basis
        private readonly FieldPhysicsEvent[] physics = new FieldPhysicsEvent[256];
        private readonly List<Collider> overlapped = new List<Collider>();
        private readonly HashSet<Rigidbody> pushed = new HashSet<Rigidbody>();
        private static readonly Collider[] overlapBuffer = new Collider[256];
        internal static int LastPhysicsEventCount { get; private set; }
        // #175 CPU scene depth: whether the world holds an image, and a test image that replaces the readback.
        private bool sceneDepthSet;
        private LiberaFxSceneDepth.CpuImage sceneDepthTest;
        private bool sceneDepthTestDirty;
        private void Awake()
        {
            NativeInstance.Check(PreparedNative.libera_effect_world_create(ProfiledMaximumEffects, LiberaFxWorkerThreads.Handle, out world));
        }
        private static LiberaFxSharedSimulation Ensure()
        {
            if (instance) return instance;
            var owner = new GameObject("LIBERA FX Shared Simulation") { hideFlags = HideFlags.HideAndDontSave };
            DontDestroyOnLoad(owner);
            instance = owner.AddComponent<LiberaFxSharedSimulation>();
            return instance;
        }
        internal static unsafe NativeResult Prewarm(byte[] bytes, PreparedHostOptions options)
        {
            if (bytes == null || bytes.Length == 0) return NativeResult.InvalidArgument;
            var owner = Ensure();
            if (owner.preparedCache == 0)
            {
                NativeInstance.Check(PreparedNative.libera_prepared_cache_create(out owner.preparedCache));
                // #259: pools prepare, grow and free hosts on Unity's LIBERA FX workers, not on threads of their own.
                var threads = NativeThreads.Workers();
                NativeInstance.Check(PreparedNative.libera_prepared_cache_set_threads(owner.preparedCache, ref threads));
            }
            // #153: the profile caps how far pools grow (preparedHostPool) and what they hold together (preparedPoolMemoryMiB).
            var tier = LiberaFxRuntimeProfile.Tier(default);
            var maximum = LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.PreparedHostPool, tier, 0);
            var mebibytes = LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.PreparedPoolMemoryMiB, tier, 0);
            NativeInstance.Check(PreparedNative.libera_prepared_cache_set_limits(owner.preparedCache,
                (uint)Math.Min(65536UL, maximum), 0, mebibytes > ulong.MaxValue / (1024 * 1024) ? ulong.MaxValue : mebibytes * 1024 * 1024));
            NativeInstance.Check(PreparedNative.libera_prepared_cache_set_idle_trim(owner.preparedCache,
                LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.PreparedPoolIdleTrimSeconds, tier, 0)));
            var host = SpawnableHostOptions.From(options);
            fixed (byte* source = bytes)
                return PreparedNative.libera_prepared_cache_prepare(owner.preparedCache, source, (ulong)bytes.Length,
                    options.capacity, options.preparationWorkers, ref host);
        }
        // NotReady when nothing was prepared for these bytes and options (play on a plain host then);
        // InsufficientWork when every prepared host is playing.
        internal static unsafe NativeResult Acquire(byte[] bytes, PreparedHostOptions options, out NativeSpawnableHost host)
        {
            host = null;
            if (!instance || instance.preparedCache == 0 || bytes == null || bytes.Length == 0) return NativeResult.NotReady;
            var settings = SpawnableHostOptions.From(options);
            NativeResult result;
            ulong value;
            fixed (byte* source = bytes)
                result = PreparedNative.libera_prepared_cache_acquire_compatible(instance.preparedCache, source,
                    (ulong)bytes.Length, ref settings, out value);
            if (result != NativeResult.Ok) return result;
            host = new NativeSpawnableHost(value, ReturnedToPreparedPool);
            host.UseNamesOf(bytes);
            return result;
        }
        /// <summary>#153 the prepared playback pools (all packages): hosts playing and idle, growth, refused acquires and
        /// Core's byte estimate (the shared packages left out). All zero before anything was prepared.</summary>
        internal static LiberaFxPreparedPoolStatistics PreparedPoolStatistics
        {
            get
            {
                var result = new LiberaFxPreparedPoolStatistics();
                if (!instance || instance.preparedCache == 0) return result;
                var stats = new NativePreparedCacheStats { structSize = (uint)Marshal.SizeOf<NativePreparedCacheStats>() };
                if (PreparedNative.libera_prepared_cache_stats(instance.preparedCache, ref stats) != NativeResult.Ok) return result;
                result.Pools = stats.pools;
                result.Hosts = stats.hosts;
                result.Active = stats.active;
                result.Idle = stats.available;
                result.Growths = stats.growths;
                result.Exhausted = stats.exhausted;
                result.ReservedBytes = stats.reservedBytes;
                result.MemoryBudgetBytes = stats.memoryBudgetBytes;
                result.Trimmed = stats.trimmed;
                result.PeakHosts = stats.peakHosts;
                result.PeakActive = stats.peakActive;
                return result;
            }
        }
        /// <summary>#153 frees idle prepared hosts of every pool down to <paramref name="keep"/> each (0 = each pool's
        /// starting capacity). Playing effects are never touched and the pools grow again when needed; the memory is
        /// returned on a background thread. Call it at a loading screen or a scene change. False before anything was
        /// prepared.</summary>
        internal static bool TrimPreparedPools(int keep = 0)
        {
            if (!instance || instance.preparedCache == 0) return false;
            return PreparedNative.libera_prepared_cache_trim(instance.preparedCache, (uint)Math.Max(0, keep)) == NativeResult.Ok;
        }
        /// <summary>#162 an effect that plays in the shared world: its basis becomes the world's when the world has none
        /// yet, so external shapes and queries before the first tick already use it.</summary>
        internal static void Adopt(CoordinateBasis effectBasis)
        {
            var owner = Ensure();
            if (owner.hasBasis) return;
            owner.basis = effectBasis;
            owner.hasBasis = true;
        }
        /// <summary>The basis the shared world converts Fields, queries and physics events with (tests).</summary>
        internal static CoordinateBasis WorldBasis => instance ? instance.basis : CoordinateBasis.Unity;
        internal static bool Queue(LiberaFxEffect component, NativeSpawnableHost host, double time, double delta)
        {
            var owner = Ensure();
            Adopt(host.CoordinateBasis);
            if (owner.running || owner.count == MaximumEffects) return false;
            if (owner.world == 0)
            {
                NativeInstance.Check(PreparedNative.libera_effect_world_create(ProfiledMaximumEffects, LiberaFxWorkerThreads.Handle, out owner.world));
                if (owner.globals != 0) NativeInstance.Check(NativeGlobals.libera_effect_world_set_global_io(owner.world, owner.globals));
            }
            for (var i = 0; i < owner.count; ++i)
                if (ReferenceEquals(owner.pending[i].host, host)) return false;
            owner.pending[owner.count++] = new Pending { component = component, host = host, time = time, delta = delta };
            return true;
        }
        internal static void KeepAlive() => Ensure();
        /// <summary>#290: the world's effects read and send to this store from the next advance on.</summary>
        internal static void UseGlobals(ulong store)
        {
            var owner = Ensure();
            if (owner.globals == store) return;
            owner.globals = store;
            if (owner.world != 0) NativeInstance.Check(NativeGlobals.libera_effect_world_set_global_io(owner.world, store));
        }
        private void LateUpdate()
        {
            AdvanceQueued();
            LiberaFxGlobals.Deliver(); // also what effects sent that advanced on their own, or that are gone
        }
        private void AdvanceQueued()
        {
            // #153: automatic shrinking of grown pools (off unless the profile sets preparedPoolIdleTrimSeconds).
            if (preparedCache != 0) PreparedNative.libera_prepared_cache_update(preparedCache);
            LiberaGpuPool.Trim(); // #278: emptied GPU pool chunks go after their hold
            if (count == 0)
            {
                LiberaFxCpuSpriteBatches.FlushIfDirty(); // #265: a batched draw that left still changes its batch
                // #290: an effect that starts later does not hear what the game sent in this frame.
                if (world != 0 && globals != 0) NativeGlobals.libera_effect_world_skip_global_signals(world);
                // #562: the wind that effects left ages without them; no call once it is gone.
                if (world != 0 && windLeft)
                    windLeft = PreparedNative.libera_effect_world_pass_time(world, Time.deltaTime, out var left) != NativeResult.Ok || left != 0;
                return;
            }
            var valid = 0;
            for (var i = 0; i < count; ++i)
            {
                var next = pending[i]; pending[i] = default;
                // Paused after it was queued: this frame has not run, so the pause drops it.
                if (!next.component || next.component.IsPaused || !next.component.SharedFrameIsCurrent(next.host)) continue;
                if (valid == 0) { basis = next.host.CoordinateBasis; hasBasis = true; }
                else if (!mixedBasisWarned && !basis.Equals(next.host.CoordinateBasis))
                {
                    // #162: Fields, queries and physics events of the world use the first effect's basis.
                    mixedBasisWarned = true;
                    Debug.LogWarning("LIBERA FX: effects with different coordinate bases share one world; its Fields and " +
                        "physics use the first effect's. Give them the same basis.");
                }
                ready[valid] = next;
                frames[valid++] = new SharedEffectFrame { host = next.host.RuntimeHandle, time = next.time, delta = next.delta };
            }
            count = 0;
            running = true;
            try
            {
                UpdateSceneDepth(valid);
                BeforeBudgetAdvance(); // #233
                NativeResult status;
                var worldDelta = 0d; // #290: the largest delta, until the frame's own delta is passed here.
                for (var index = 0; index < valid; ++index) worldDelta = Math.Max(worldDelta, frames[index].delta);
                fixed (SharedEffectFrame* data = frames)
                    status = PreparedNative.libera_effect_world_advance(world, data, (uint)valid, worldDelta);
                windLeft = true;
                LastPhysicsEventCount = 0;
                AfterBudgetAdvance(status == NativeResult.Ok ? valid : 0); // #233
                if (status == NativeResult.Ok)
                {
                    ApplyPhysicsEvents();
                    ReportDanglingReads(); // #203 stage C
                }
                // Preflight errors execute nothing; fall back per instance on the
                // owner thread. A failed instance never suppresses other effects.
                // #265: the CPU sprites the completions draw join batches, built once after them (End).
                LiberaFxCpuSpriteBatches.Begin(valid > 1);
                try
                {
                // #278: one GPU pool scope around the completions: each pool chunk steps once per kernel for all.
                LiberaGpuPool.BeginScope();
                try
                {
                    for (var i = 0; i < valid; ++i)
                    {
                        var next = ready[i]; ready[i] = default;
                        if (!next.component || !next.component.SharedFrameIsCurrent(next.host)) continue;
                        next.component.CompleteSharedFrame(next.host, next.time, next.delta,
                            status == NativeResult.Ok ? frames[i].result : next.host.Advance(next.time, next.delta), valid);
                    }
                }
                finally { LiberaGpuPool.EndScope(); }
                }
                finally { LiberaFxCpuSpriteBatches.End(); }
            }
            finally { running = false; }
        }
        /// <summary>#175 tests: CPU particles in the shared world collide with this linear depth image (Unity units
        /// along the view, row 0 at the top) instead of the camera's; camera: 16 doubles, row-major, columns Right,
        /// Up, Forward (view), Position. A null depth ends it.</summary>
        internal static void SetSceneDepthForTest(float[] depth, int width, int height, double[] camera, double p00, double p11)
        {
            var owner = Ensure();
            owner.sceneDepthTestDirty = true;
            owner.sceneDepthTest = depth == null ? null : new LiberaFxSceneDepth.CpuImage { depth = depth, width = width, height = height, p00 = p00, p11 = p11 };
            if (depth != null) Array.Copy(camera, owner.sceneDepthTest.camera, 16);
        }
        // #175: CPU particles that Collide with the scene depth get the newest small copy of the camera's depth (or
        // the test image); the image is cleared when no effect reads it any more.
        private void UpdateSceneDepth(int valid)
        {
            if (sceneDepthTest != null || sceneDepthTestDirty)
            {
                LiberaFxSceneDepth.CpuWanted = false;
                if (sceneDepthTestDirty) SetSceneDepth(sceneDepthTest);
                sceneDepthTestDirty = false;
                return;
            }
            if (LiberaFxGraphics.Missing) return; // no camera has a depth
            var uses = false;
            LiberaFxEffect reader = null;
            for (var i = 0; i < valid && !uses; ++i)
            {
                reader = ready[i].component;
                uses = PreparedNative.libera_spawnable_host_uses_scene_depth(frames[i].host, out var flag) == NativeResult.Ok && flag != 0;
            }
            LiberaFxSceneDepth.CpuWanted = uses;
            if (!uses)
            {
                if (sceneDepthSet) SetSceneDepth(null);
                return;
            }
            LiberaFxSceneDepth.Want(reader.ResolveEffectCamera());
            var image = LiberaFxSceneDepth.ConsumeCpu();
            if (image != null) SetSceneDepth(image);
        }
        private void SetSceneDepth(LiberaFxSceneDepth.CpuImage image)
        {
            var native = new NativeSceneDepthImage();
            if (image != null)
            {
                for (var i = 0; i < 16; ++i) native.cameraTransform[i] = image.camera[i];
                native.p00 = image.p00;
                native.p11 = image.p11;
                native.width = (uint)image.width;
                native.height = (uint)image.height;
            }
            fixed (float* depth = image?.depth)
            {
                native.depth = depth;
                sceneDepthSet = PreparedNative.libera_effect_world_set_scene_depth(world, ref native, ref basis) == NativeResult.Ok && image != null;
            }
        }
        // Published Fields with "Also push engine physics" push the rigid bodies in reach (§8 part 3):
        // a burst is one velocity change, otherwise an acceleration this frame.
        private void ApplyPhysicsEvents()
        {
            uint total;
            fixed (FieldPhysicsEvent* data = physics)
                if (PreparedNative.libera_effect_world_physics_events(world, ref basis, data, (uint)physics.Length, out total) != NativeResult.Ok) return;
            var count = (int)Math.Min(total, (uint)physics.Length);
            LastPhysicsEventCount = count;
            for (var i = 0; i < count; ++i)
            {
                var e = physics[i];
                if (!(e.radius > 0) || e.strength == 0) continue;
                var center = new Vector3((float)e.position[0], (float)e.position[1], (float)e.position[2]);
                var axis = new Vector3((float)e.direction[0], (float)e.direction[1], (float)e.direction[2]);
                var hits = Physics.OverlapSphereNonAlloc(center, (float)e.radius, overlapBuffer, ~0, QueryTriggerInteraction.Ignore);
                pushed.Clear();
                for (var h = 0; h < hits; ++h)
                {
                    var body = overlapBuffer[h].attachedRigidbody;
                    if (!body || body.isKinematic || !pushed.Add(body)) continue;
                    var offset = body.worldCenterOfMass - center;
                    var weight = Mathf.Clamp01(1f - offset.magnitude / (float)e.radius);
                    var direction = e.forceMode == 1 ? axis : e.forceMode == 2 ? Vector3.Cross(axis, offset).normalized : -offset.normalized;
                    var push = direction * (float)e.strength * weight;
                    body.AddForce(push, e.impulse != 0 ? ForceMode.VelocityChange : ForceMode.Acceleration);
                }
            }
        }
        // Tags as UTF-8 C strings (at most 64), freed after the call.
        private static NativeResult WithTags(IReadOnlyList<string> tags, Func<IntPtr[], int, NativeResult> call)
        {
            var pointers = new IntPtr[Math.Max(1, Math.Min(64, tags?.Count ?? 0))];
            var used = 0;
            try
            {
                if (tags != null)
                    foreach (var tag in tags)
                    {
                        if (string.IsNullOrEmpty(tag) || used == 64) continue;
                        var bytes = Encoding.UTF8.GetBytes(tag);
                        var memory = Marshal.AllocHGlobal(bytes.Length + 1);
                        Marshal.Copy(bytes, 0, memory, bytes.Length);
                        Marshal.WriteByte(memory, bytes.Length, 0);
                        pointers[used++] = memory;
                    }
                return call(pointers, used);
            }
            finally { for (var i = 0; i < used; ++i) Marshal.FreeHGlobal(pointers[i]); }
        }
        // W7a (Libera Field Source): a shape stays registered until removed. #100: effects whose hosts are
        // listed in ignored (at most 64) do not see it.
        internal static bool SetExternalShape(ulong id, IReadOnlyList<string> tags, ExternalFieldShape shape, ulong[] ignored = null, int ignoredCount = 0)
        {
            var owner = Ensure();
            if (owner.world == 0) return false;
            return WithTags(tags, (pointers, used) =>
            {
                fixed (IntPtr* data = pointers)
                fixed (ulong* hosts = ignored)
                    return PreparedNative.libera_effect_world_set_external_shape(owner.world, id, data, (uint)used, ref shape, ref owner.basis,
                        ignoredCount > 0 ? hosts : null, (uint)ignoredCount);
            }) == NativeResult.Ok;
        }
        internal static void RemoveExternalShape(ulong id)
        {
            if (instance && instance.world != 0) PreparedNative.libera_effect_world_remove_external_shape(instance.world, id);
        }
        // W7b (Libera Field Receiver): the published Fields of the last Libera frame.
        internal static bool QueryFields(IReadOnlyList<string> tags, uint mode, uint combine, Vector3 position, out FieldQueryResult result)
        {
            result = default;
            if (!instance || instance.world == 0) return false;
            var owner = instance;
            var found = default(FieldQueryResult);
            var status = WithTags(tags, (pointers, used) =>
            {
                double* p = stackalloc double[3];
                p[0] = position.x; p[1] = position.y; p[2] = position.z;
                fixed (IntPtr* data = pointers)
                    return PreparedNative.libera_effect_world_query_fields(owner.world, data, (uint)used, mode, combine, p, ref owner.basis, out found);
            });
            result = found;
            return status == NativeResult.Ok;
        }
        // #144 stage 5: the World Field origin F (Unity world, double). Effects exchange Field data relative to F; unset,
        // it is the first effect's origin at the first advance. Moving it clears the lingering wind.
        internal static bool SetFieldOrigin(double x, double y, double z)
        {
            var owner = Ensure();
            if (owner.world == 0) return false;
            double* p = stackalloc double[3];
            p[0] = x; p[1] = y; p[2] = z;
            return NativeOrigin.libera_effect_world_set_field_origin(owner.world, p, ref owner.basis) == NativeResult.Ok;
        }
        internal static bool GetFieldOrigin(out Vector3 position)
        {
            position = default;
            if (!instance || instance.world == 0) return false;
            double* p = stackalloc double[3];
            if (NativeOrigin.libera_effect_world_get_field_origin(instance.world, ref instance.basis, p) != NativeResult.Ok) return false;
            position = new Vector3((float)p[0], (float)p[1], (float)p[2]);
            return true;
        }
        private void OnDestroy()
        {
            if (world != 0) { PreparedNative.libera_effect_world_release(world); world = 0; }
            if (preparedCache != 0) { PreparedNative.libera_prepared_cache_release(preparedCache); preparedCache = 0; }
            if (instance == this) instance = null;
        }
    }
}
