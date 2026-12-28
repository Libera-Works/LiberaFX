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
    // #290: LiberaEffectFrame.flags, for an effect the game advances by hand.
    internal static class LiberaFxFrameFlags
    {
        public const uint AllSteps = 1, Hold = 2;
        public const double MaximumSeconds = 10; // LIBERA_ADVANCE_BY_MAXIMUM_SECONDS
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
            var native = NativeSpawnableHostPoolOptions.From(options);
            var threads = NativeThreads.Workers(); // #259: preparation on Unity's workers
            fixed (byte* source = bytes)
                result = LiberaNative.libera_spawnable_host_pool_create_ex(source, (ulong)bytes.Length, &native,
                    &threads, out value);
            if (result == NativeResult.Ok) pool = new NativePreparedHostPool(value);
            return result;
        }
        public NativePreparedHostPool(byte[] bytes, PreparedHostOptions options)
        {
            if (bytes == null || bytes.Length == 0) throw new ArgumentException("Empty effect package.");
            var native = NativeSpawnableHostPoolOptions.From(options);
            var threads = NativeThreads.Workers();
            fixed (byte* source = bytes)
                NativeInstance.Check(LiberaNative.libera_spawnable_host_pool_create_ex(source, (ulong)bytes.Length, &native,
                    &threads, out handle));
            returned = OnReturn;
        }
        public NativeResult Acquire(out NativeSpawnableHost host)
        {
            host = null;
            if (owner != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            if (handle == 0) return NativeResult.InvalidHandle;
            if (retiring) return NativeResult.NotReady;
            var result = LiberaNative.libera_spawnable_host_pool_acquire(handle, out var value);
            if (result == NativeResult.Ok) { ++active; host = new NativeSpawnableHost(value, returned); }
            return result;
        }
        public NativeResult Release()
        {
            if (owner != System.Threading.Thread.CurrentThread.ManagedThreadId) return NativeResult.Busy;
            if (handle == 0) return NativeResult.Ok;
            var result = LiberaNative.libera_spawnable_host_pool_release(handle);
            if (result == NativeResult.Ok) handle = 0;
            return result;
        }
        public void Dispose() { NativeInstance.Check(Release()); }
    }
}

namespace LiberaFx
{
    using LiberaFx.Unity;

    internal unsafe partial struct NativeThreads
    {
        internal static NativeThreads Workers() => new NativeThreads {
            structSize = (uint)Marshal.SizeOf<NativeThreads>(), workerThreads = LiberaFxWorkerThreads.Handle };
    }
}

namespace LiberaFx
{
    using LiberaFx.Unity;

    internal unsafe partial struct NativeSpawnableHostOptions
    {
        // #251: the threads a host advancing on its own may use for large systems' lanes (LiberaFxWorkerThreads).
        internal static NativeSpawnableHostOptions From(PreparedHostOptions options) => new NativeSpawnableHostOptions {
            structSize = (uint)Marshal.SizeOf<NativeSpawnableHostOptions>(),
            maxActivePerTemplate = options.maxActivePerTemplate, memoryBudgetBytesPerTemplate = options.memoryBudgetBytesPerTemplate,
            eventCapacity = options.eventCapacity,
            instructionBudget = options.instructionBudget, cpuParticleBatching = 1, topologyBackend = options.topologyBackend,
            workerThreads = LiberaFxWorkerThreads.Handle };
    }
}

namespace LiberaFx
{
    using LiberaFx.Unity;

    internal unsafe partial struct NativeSpawnableHostPoolOptions
    {
        internal static NativeSpawnableHostPoolOptions From(PreparedHostOptions options) => new NativeSpawnableHostPoolOptions {
            capacity = options.capacity, preparationWorkers = options.preparationWorkers,
            eventCapacity = options.eventCapacity, instructionBudget = options.instructionBudget,
            maxActivePerTemplate = options.maxActivePerTemplate, memoryBudgetBytesPerTemplate = options.memoryBudgetBytesPerTemplate,
            maximumCapacity = options.capacity };
    }
}
