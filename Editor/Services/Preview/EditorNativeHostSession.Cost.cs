using System.Runtime.InteropServices;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #271: where the host's CPU time went since cost timing was turned on (cumulative nanoseconds, LbCostTiming.h).
/// The rest of each frame (parent graph, Spawn and Signal routing, scheduling) is the total minus the three sections.
/// </summary>
public sealed record NativeCostTiming(ulong Frames, ulong TotalNs, ulong ParticlesNs, ulong ChildrenNs, ulong FieldTopologyNs,
    ulong WorldFieldsNs, ulong LingeringWindNs, ulong SimulationFieldsNs);

// #271: the Statistics card's CPU cost measurement runs the host in a native effect world, on one thread or with worker
// threads the editor starts and hands over (Form B of docs/design/thread-provider.md: LIBERA FX never starts threads).
public sealed partial class EditorNativeHostSession
{
    private ulong _workerThreads;
    private readonly List<Thread> _workers = [];

    /// <summary>True when the native runtime has the #271 cost timing.</summary>
    public bool SupportsCostTiming => NativeLibrary.TryGetExport(_library, "libera_spawnable_host_cost_timing", out _);

    /// <summary>
    /// From now on the session advances through an effect world (one thread when <paramref name="lanes"/> is 1; else
    /// lanes - 1 worker threads, 1 to 15, that the session starts and stops). Before any budget profile.
    /// </summary>
    public void UseEffectWorld(int lanes = 1)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (_world != 0) throw new InvalidOperationException("The session already advances through an effect world.");
        if (lanes is < 1 or > 16) throw new ArgumentOutOfRangeException(nameof(lanes), "lanes must be 1..16.");
        if (lanes > 1)
        {
            var workers = (uint)(lanes - 1);
            Check(Fn<CreateWorkers>("libera_worker_threads_create")(workers, out var threads));
            _workerThreads = threads;
            var main = Fn<WorkerMain>("libera_worker_threads_main");
            for (var index = 0u; index < workers; ++index)
            {
                var lane = index;
                var thread = new Thread(() => main(threads, lane)) { IsBackground = true, Name = $"LIBERA FX worker {lane}" };
                _workers.Add(thread);
                thread.Start();
            }
        }
        Check(Fn<CreateWorld>("libera_effect_world_create")(16, _workerThreads, out var world));
        _world = world;
    }

    /// <summary>On: counting starts from zero. Off: the runtime reads no clocks.</summary>
    public void SetCostTiming(bool on)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<SetCost>("libera_spawnable_host_set_cost_timing")(_handle, on ? 1u : 0u));
    }

    public NativeCostTiming ReadCostTiming()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var data = new CostTimingData { StructSize = (uint)Marshal.SizeOf<CostTimingData>() };
        Check(Fn<ReadCost>("libera_spawnable_host_cost_timing")(_handle, ref data));
        return new(data.Frames, data.TotalNs, data.ParticlesNs, data.ChildrenNs, data.FieldTopologyNs,
            data.WorldFieldsNs, data.LingeringWindNs, data.SimulationFieldsNs);
    }

    private void ReleaseWorkerThreads()
    {
        if (_workerThreads == 0) return;
        var threads = _workerThreads;
        _workerThreads = 0;
        Check(Fn<ReleaseHandle>("libera_worker_threads_stop")(threads));
        foreach (var worker in _workers) worker.Join();
        _workers.Clear();
        Check(Fn<ReleaseHandle>("libera_worker_threads_release")(threads));
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct CostTimingData
    {
        public uint StructSize, Reserved;
        public ulong Frames, TotalNs, ParticlesNs, ChildrenNs, FieldTopologyNs, WorldFieldsNs, LingeringWindNs, SimulationFieldsNs;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int CreateWorkers(uint workers, out ulong threads);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int WorkerMain(ulong threads, uint index);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetCost(ulong host, uint on);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadCost(ulong host, ref CostTimingData data);
}
