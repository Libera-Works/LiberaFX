using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    /// <summary>Where CPU particle topologies are built (#88, docs/design/topology-backend.md). GPU particles always
    /// build theirs on the GPU.</summary>
    public enum LiberaFxTopologyBackend
    {
        /// <summary>Follow the particle type: CPU particles on the CPU, GPU particles on the GPU.</summary>
        Parent = 0,
        /// <summary>CPU particle topologies run the GPU topology kernels too (same strips; the CPU when compute cannot).</summary>
        ComputeOnly = 1
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    public struct PreparedHostOptions
    {
        public uint capacity, preparationWorkers, eventCapacity, instructionBudget;
        public uint topologyBackend; // #88 LiberaFxTopologyBackend: 0 Parent, 1 ComputeOnly
        public uint maxActivePerTemplate; // #376: 0 = Core's own limit
        public ulong memoryBudgetBytesPerTemplate; // 0 = Core's own limit
    }
    // liberafx/LiberaFX.h LiberaSpawnableHostPoolOptions (#153). NativePreparedHostPool keeps its fixed size
    // (maximumCapacity = capacity); the prepared cache behind LiberaFxEffect grows.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativeHostPoolOptions
    {
        public uint capacity, preparationWorkers, eventCapacity, instructionBudget;
        public uint maxActivePerTemplate, reserved;
        public ulong memoryBudgetBytesPerTemplate;
        public uint maximumCapacity, growthChunk;
        public ulong memoryBudgetBytes;
        internal static NativeHostPoolOptions From(PreparedHostOptions options) => new NativeHostPoolOptions {
            capacity = options.capacity, preparationWorkers = options.preparationWorkers,
            eventCapacity = options.eventCapacity, instructionBudget = options.instructionBudget,
            maxActivePerTemplate = options.maxActivePerTemplate, memoryBudgetBytesPerTemplate = options.memoryBudgetBytesPerTemplate,
            maximumCapacity = options.capacity };
    }
    // liberafx/Playback.h LiberaPreparedCacheStats (#153).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct NativePreparedCacheStats
    {
        public uint structSize, pools;
        public ulong hosts, active, available, preparing, growths, exhausted, reservedBytes, memoryBudgetBytes;
        public ulong trimmed, peakHosts, peakActive;
    }
    // liberafx/CustomNodes.h LiberaSpawnableHostOptions (#139); zero keeps Core's defaults.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct SpawnableHostOptions
    {
        public uint structSize, maxActivePerTemplate;
        public ulong memoryBudgetBytesPerTemplate;
        public uint eventCapacity, instructionBudget, cpuParticleBatching, topologyBackend; // #88: 0 Parent, 1 ComputeOnly
        // #251: the threads a host advancing on its own may use for large systems' lanes (LiberaFxWorkerThreads).
        public uint lanes, reserved;
        public ulong parallelFor, parallelForUser, workerThreads;
        internal static SpawnableHostOptions From(PreparedHostOptions options) => new SpawnableHostOptions {
            structSize = (uint)Marshal.SizeOf<SpawnableHostOptions>(),
            maxActivePerTemplate = options.maxActivePerTemplate, memoryBudgetBytesPerTemplate = options.memoryBudgetBytesPerTemplate,
            eventCapacity = options.eventCapacity,
            instructionBudget = options.instructionBudget, cpuParticleBatching = 1, topologyBackend = options.topologyBackend,
            workerThreads = LiberaFxWorkerThreads.Handle };
    }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct SharedEffectFrame
    {
        public ulong host;
        public double time, delta;
        public NativeResult result;
        public uint flags; // LiberaFxFrameFlags
    }
    // #290: LiberaEffectFrame.flags, for an effect the game advances by hand.
    internal static class LiberaFxFrameFlags
    {
        public const uint AllSteps = 1, Hold = 2;
        public const double MaximumSeconds = 10; // LIBERA_ADVANCE_BY_MAXIMUM_SECONDS
    }
    // #290: LiberaInstanceOptions.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeInstanceOptions
    {
        public const uint Seed = 1, TimeScale = 2, BudgetPriority = 4, Hidden = 8, Frozen = 16;
        public uint size;
        public byte** tags;
        public uint tagCount;
        public uint flags;
        public uint seed;
        public double timeScale;
        public int budgetPriority;
        public uint reserved;
    }
    // #175 CPU scene depth: a small linear depth image for CPU particles (LiberaSceneDepthImage). cameraTransform is
    // row-major with the columns Right, Up, Forward (view) and Position in host coordinates; depth in host units along
    // Forward, row 0 at the top, 0 = nothing drawn.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeSceneDepthImage
    {
        public fixed double cameraTransform[16];
        public double p00, p11;
        public uint width, height;
        public float* depth;
    }
    // World Field glue (world-layers.md §8), host coordinates.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct ExternalFieldShape
    {
        public uint type, reserved; // 0 sphere, 1 capsule, 2 box
        public fixed double center[3];
        public fixed double axes[9];
        public fixed double extent[3];
        public fixed double velocity[3];
        // #100 (actor-field.md): multiplies the readers' push; four values readers get from the nearest shape.
        public double strength;
        public fixed double channels[4];
    }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct FieldQueryResult
    {
        public double influence, inside, distance, count;
        public fixed double direction[3];
        public fixed double nearest[3];
        public fixed double force[3];
    }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct FieldPhysicsEvent
    {
        public fixed double position[3];
        public fixed double direction[3];
        public double radius, strength;
        public uint forceMode, impulse; // 0 attract, 1 along direction, 2 vortex
    }
    // liberafx/Playback.h LiberaThreads (#259): Unity hands its form B workers; they also run the pools'
    // background jobs (growth, freeing trimmed hosts). 0 workers = everything on the owner thread.
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeThreads
    {
        public uint structSize, lanes;
        public IntPtr parallelFor, parallelForUser;
        public ulong workerThreads;
        public IntPtr runInBackground, backgroundUser;
        internal static NativeThreads Workers() => new NativeThreads {
            structSize = (uint)Marshal.SizeOf<NativeThreads>(), workerThreads = LiberaFxWorkerThreads.Handle };
    }
    internal static unsafe class PreparedNative
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_pool_create_ex(byte* bytes, ulong count,
            ref NativeHostPoolOptions options, ref NativeThreads threads, out ulong pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_set_threads(ulong cache, ref NativeThreads threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_pool_acquire(ulong pool, out ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_pool_acquire_with_options(ulong pool, NativeInstanceOptions* options, out ulong host);
        // Core's prepared playback cache (liberafx/Playback.h, #139).
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_create_ex(byte* bytes, ulong count, ref SpawnableHostOptions options,
            out ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_create(out ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_release(ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_prepare(ulong cache, byte* bytes, ulong count, uint capacity,
            uint preparationWorkers, ref SpawnableHostOptions host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_acquire_compatible(ulong cache, byte* bytes, ulong count,
            ref SpawnableHostOptions host, out ulong outHost);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_set_limits(ulong cache, uint maximumCapacity, uint growthChunk,
            ulong memoryBudgetBytes);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_stats(ulong cache, ref NativePreparedCacheStats stats);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_trim(ulong cache, uint keep);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_set_idle_trim(ulong cache, double seconds);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_prepared_cache_update(ulong cache);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_pool_release(ulong pool);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_worker_safe(ulong host, out uint safe);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_execution_capabilities(ulong host, out uint flags);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_create(uint maximumEffects, ulong workerThreads, out ulong world);
        // #251 form B: LiberaFxWorkerThreads starts the threads that run libera_worker_threads_main.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_worker_threads_create(uint workers, out ulong threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_worker_threads_main(ulong threads, uint index);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_worker_threads_stop(ulong threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_worker_threads_release(ulong threads);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_pass_time(ulong world, double delta, out uint left);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_advance(ulong world, SharedEffectFrame* frames, uint count, double worldDelta);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_release(ulong world);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_set_scene_depth(ulong world, ref NativeSceneDepthImage image, ref CoordinateBasis basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_uses_scene_depth(ulong host, out uint uses);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_set_external_shape_by_id(ulong world, ulong id, ulong* tags, uint tagCount,
            ref ExternalFieldShape shape, ref CoordinateBasis basis, ulong* ignoredHosts, uint ignoredHostCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_remove_external_shape(ulong world, ulong id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_query_fields_by_id(ulong world, ulong* tags, uint tagCount, uint mode, uint combine,
            double* position, ref CoordinateBasis basis, out FieldQueryResult result);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_physics_events(ulong world, ref CoordinateBasis basis, FieldPhysicsEvent* events,
            uint capacity, out uint count);
    }
    // Explicit loading-time preparation. Dispose hosts on their creating thread
    // before disposing the pool; Busy does not silently discard its handle.
    public sealed unsafe class NativePreparedHostPool : IDisposable
    {
        private ulong handle;
        private int active;
        private bool retiring;
        private Action returned;
        private readonly int owner = System.Threading.Thread.CurrentThread.ManagedThreadId;
        private NativePreparedHostPool(ulong value) { handle = value; returned = OnReturn; }
        private void OnReturn() { --active; if (retiring && active == 0) Release(); }
        internal void CloseWhenIdle() { retiring = true; if (active == 0) Release(); }
        public static NativeResult Create(byte[] bytes, PreparedHostOptions options, out NativePreparedHostPool pool)
        {
            pool = null;
            if (bytes == null || bytes.Length == 0) return NativeResult.InvalidArgument;
            NativeResult result;
            ulong value;
            var native = NativeHostPoolOptions.From(options);
            var threads = NativeThreads.Workers(); // #259: preparation on Unity's workers
            fixed (byte* source = bytes)
                result = PreparedNative.libera_spawnable_host_pool_create_ex(source, (ulong)bytes.Length, ref native,
                    ref threads, out value);
            if (result == NativeResult.Ok) pool = new NativePreparedHostPool(value);
            return result;
        }
        public NativePreparedHostPool(byte[] bytes, PreparedHostOptions options)
        {
            if (bytes == null || bytes.Length == 0) throw new ArgumentException("Empty effect package.");
            var native = NativeHostPoolOptions.From(options);
            var threads = NativeThreads.Workers();
            fixed (byte* source = bytes)
                NativeInstance.Check(PreparedNative.libera_spawnable_host_pool_create_ex(source, (ulong)bytes.Length, ref native,
                    ref threads, out handle));
            returned = OnReturn;
        }
        public NativeResult Acquire(out NativeSpawnableHost host)
        {
            host = null;
            if (owner != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            if (handle == 0) return NativeResult.InvalidHandle;
            if (retiring) return NativeResult.NotReady;
            var result = PreparedNative.libera_spawnable_host_pool_acquire(handle, out var value);
            if (result == NativeResult.Ok) { ++active; host = new NativeSpawnableHost(value, returned); }
            return result;
        }
        public NativeResult Release()
        {
            if (owner != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            if (handle == 0) return NativeResult.Ok;
            var result = PreparedNative.libera_spawnable_host_pool_release(handle);
            if (result == NativeResult.Ok) handle = 0;
            return result;
        }
        public void Dispose() { NativeInstance.Check(Release()); }
    }
}
