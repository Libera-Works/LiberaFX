using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Preview;

public sealed record EditorNativeGameIoEvent(Guid ContainerId, ulong InstanceId, string PortName,
    byte Kind, double[] Values, double[] Position);

public sealed record SpawnableSessionEvent(Guid ContainerId, ulong InstanceId, uint Kind, double Time, ulong Seed,
    Guid SignalNodeId = default);
public sealed record SpawnableSessionValue(double[] Lanes, int Width);

public sealed class NativeHostException(int result, EffectFailure? failure = null) : InvalidOperationException(result == UnknownCustomNode
    ? "The effect has a node that runs the game's own C++ code, which the editor does not have. It plays in a game that registers the node."
    : "Native preview host failed with result " + result + ".")
{
    private const int UnknownCustomNode = 12; // LbRuntimeResult.h

    public int Result { get; } = result;
    /// <summary>#445: an error while the effect played, with the nodes it may come from; null for any other call.</summary>
    public EffectFailure? Failure { get; } = failure;
    /// <summary>#328: only a game that registers the effect's C++ nodes can play it.</summary>
    public bool NeedsGameCode => Result == UnknownCustomNode;
}

public sealed partial class EditorNativeHostSession : IDisposable
{
    private readonly nint _library;
    private readonly SpawnableGroupPackage _package;
    private readonly Dictionary<string, Delegate> _functions = [];
    private readonly Dictionary<(Guid Container, ulong Instance), double> _instances = [];
    private readonly List<SpawnableSessionEvent> _events = [];
    private readonly List<EditorNativeGameIoEvent> _gameEvents = [];
    private ulong _handle;
    private bool _disposed;
    private bool _counted;
    private bool _finished, _warm;
    private static int _activeOwners;
    public static int ActiveOwnerCount => Volatile.Read(ref _activeOwners);
    public int ActiveCount => _instances.Count;
    /// <summary>For a test that gives the host what an engine gives it.</summary>
    internal ulong Handle => _handle;
    public bool RootVisible => !_finished;
    public IReadOnlyList<SpawnableSessionEvent> Events => _events;
    public IReadOnlyList<EditorNativeGameIoEvent> GameIoEvents => _gameEvents;
    public IReadOnlyList<(Guid Container, ulong Instance)> ActiveInstances => _package.Templates
        .SelectMany(template => _instances.Keys.Where(key => key.Container == template.ContainerId)
            .OrderBy(key => key.Instance)).ToArray();

    public EditorNativeHostSession(SpawnableGroupPackage package, string library, uint instructionBudget = 10000)
    {
        _package = package;
        _library = NativeLibrary.Load(library);
        try
        {
            if (!NativeLibrary.TryGetExport(_library, "libera_spawnable_host_create", out _))
            {
                throw new NotSupportedException("The native runtime does not support LFXP package hosts.");
            }
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(Fn<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length,
                0, 0, 128, instructionBudget, out _handle)); // 0: the default limits of running instances
            _counted = true;
            Interlocked.Increment(ref _activeOwners);
            SupplyEngineMeshes();
        }
        catch { Dispose(); throw; }
    }

    // #103: Engine Mesh Point Sets use the previews a connected engine sent (PointSets.EngineMeshPreviews); a mesh
    // without one stays empty. The editor host's coordinate basis is effect space, as the previews are.
    private void SupplyEngineMeshes()
    {
        if (!NativeLibrary.TryGetExport(_library, "libera_spawnable_host_point_set_mesh_identities", out _)) return;
        var identities = Fn<MeshIdentities>("libera_spawnable_host_point_set_mesh_identities");
        if (identities(_handle, null, 0, out var bytes, out _) != 4 || bytes == 0) return;
        var buffer = new byte[bytes];
        Check(identities(_handle, buffer, bytes, out bytes, out _));
        foreach (var identity in System.Text.Encoding.UTF8.GetString(buffer).Split('\0', StringSplitOptions.RemoveEmptyEntries))
        {
            if (!PointSets.EngineMeshPreviews.TryGet(identity, out var preview)) continue;
            var indices = Array.ConvertAll(preview.Indices, index => (uint)index);
            Check(Fn<SetMesh>("libera_spawnable_host_set_point_set_mesh")(_handle, identity, preview.Vertices,
                (uint)preview.PointCount, indices, (uint)indices.Length));
        }
    }

    /// <summary>#271: the wall time of the last Advance's native calls (event draining not included).</summary>
    public double LastAdvanceSeconds { get; private set; }

    /// <summary>The first call takes the whole Effect Warmup: an engine spreads a heavy one over several frames for its GPU
    /// (#630), but nothing is drawn here, and a measured time must not count those frames.</summary>
    public void Advance(double time, double delta = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        LastAdvanceSeconds = 0;
        Step(time, delta, false);
        if (_warm || _package.WarmupTime == 0) return;
        _warm = true;
        if (RootVisible) Step(0, 0, true);
    }

    private void Step(double time, double delta, bool allSteps)
    {
        for (var attempt = 0; attempt < 64; ++attempt)
        {
            var start = System.Diagnostics.Stopwatch.GetTimestamp();
            var result = _world != 0 ? AdvanceThroughWorld(time, delta, allSteps) // #233
                : allSteps ? Fn<AdvanceHostBy>("libera_spawnable_host_advance_by")(_handle, delta)
                : Fn<AdvanceHost>("libera_spawnable_host_advance")(_handle, time, delta);
            LastAdvanceSeconds += System.Diagnostics.Stopwatch.GetElapsedTime(start).TotalSeconds; // #271
            Drain();
            if (result == 6) continue;
            CheckPlay(result);
            Check(Fn<Finished>("libera_spawnable_host_root_finished")(_handle, out var finished));
            _finished = finished != 0;
            return;
        }
        throw new InvalidOperationException("Native preview exceeded its bounded event-drain budget.");
    }

    public void SendSignal(Guid node)
    {
        CheckPlay(TrySendSignal(node));
    }

    public int TrySendSignal(Guid node)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var result = Fn<Dispatch>("libera_spawnable_host_dispatch_signal")(_handle, Id(node));
        Drain();
        Check(Fn<Finished>("libera_spawnable_host_root_finished")(_handle, out var finished));
        _finished = finished != 0;
        return result;
    }

    public void Stop()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<Release>("libera_spawnable_host_stop")(_handle));
        Drain();
        _finished = true;
    }

    /// <summary>#290: Finish; a negative time means no limit.</summary>
    public void Finish(double seconds = -1)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<FinishHost>("libera_spawnable_host_finish")(_handle, seconds));
        Drain();
        Check(Fn<Finished>("libera_spawnable_host_root_finished")(_handle, out var finished));
        _finished = finished != 0;
    }

    public void ForceTerminate(Guid container, ulong instance)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<Force>("libera_spawnable_host_force_terminate")(_handle, 1, Id(container), instance));
        Drain();
    }

    private void Drain()
    {
        while (true)
        {
            Check(Fn<NextEvent>("libera_spawnable_host_next_event")(_handle, out var item, out var has));
            if (has == 0) break;
            var container = new Guid(item.Container, bigEndian: true);
            if (_events.Count >= 100_000)
                throw new InvalidDataException("Native preview event history exceeded its bounded limit; resync preview.");
            _events.Add(new(container, item.Instance, item.Kind, item.Time, item.Seed,
                new Guid(item.Signal, bigEndian: true)));
            if (item.Kind == 1) _instances.Add((container, item.Instance), item.Time);
            else if (item.Kind is 2 or 3 || (item.Kind == 5 && item.Instance != 0))
            {
                _instances.Remove((container, item.Instance));
            }
            else if (item.Kind == 5 && container == Guid.Empty && item.Instance == 0)
            {
                _instances.Clear();
            }
        }
        while (true)
        {
            Check(Fn<NextGameEvent>("libera_spawnable_host_next_game_io_event")(_handle, out var item, out var has));
            if (has == 0) break;
            if (item.Port >= _package.GameIoPorts.Count || item.Width > 16)
                throw new InvalidDataException("Native preview returned an invalid Game I/O event.");
            if (_gameEvents.Count >= 100_000)
                throw new InvalidDataException("Native preview Game I/O history exceeded its bounded limit; resync preview.");
            _gameEvents.Add(new(new Guid(item.Container, bigEndian: true), item.Instance,
                // #290: a global port is named by its id; people read the name.
                _package.GlobalGameIo.FirstOrDefault(global => global.Port == (int)item.Port)?.Name ?? _package.GameIoPorts[(int)item.Port].Name, item.Kind, item.Values[..item.Width], item.Position));
        }
    }

    public double InstanceStartTime(Guid container, ulong instance) => _instances[(container, instance)];
    public SpawnableSessionValue ReadRoot(Guid node)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<ReadRootValue>("libera_spawnable_host_root_value")(_handle, Id(node), out var value));
        return Value(value);
    }
    public SpawnableSessionValue Read(Guid container, ulong instance, Guid node)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<ReadChildValue>("libera_spawnable_host_child_value")(_handle, Id(container), instance, Id(node), out var value));
        return Value(value);
    }

    private static SpawnableSessionValue Value(HostValue value)
    {
        if (value.Width is < 1 or > 4) throw new InvalidDataException("Invalid native preview value width.");
        return new([value.X, value.Y, value.Z, value.W], (int)value.Width);
    }
    private static byte[] Id(Guid id)
    {
        var bytes = new byte[16];
        id.TryWriteBytes(bytes, bigEndian: true, out _);
        return bytes;
    }
    private T Fn<T>(string name) where T : Delegate
    {
        if (!_functions.TryGetValue(name, out var value))
            _functions.Add(name, value = Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name)));
        return (T)value;
    }
    /// <summary>#445, #352: what the host tells of itself: the nodes of `error` (what a call just returned, 0 for none) and the
    /// Output Signals that were sent.</summary>
    public PreviewReport Report(int error = 0)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var copy = Fn<CopyReport>("libera_spawnable_host_copy_preview_report");
        Check(copy(_handle, error, null, 0, out var size));
        var text = new byte[size];
        Check(copy(_handle, error, text, size, out _));
        using var json = System.Text.Json.JsonDocument.Parse(text);
        return PreviewReport.Read(json.RootElement) ?? throw new InvalidDataException("The runtime's preview report cannot be read.");
    }

    private void CheckPlay(int result)
    {
        if (result != 0) throw new NativeHostException(result, Report(result).Failure);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int CopyReport(ulong host, int error, byte[]? text, ulong capacity, out ulong size);

    private static void Check(int result)
    {
        if (result != 0)
        {
            throw new NativeHostException(result);
        }
    }
    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        try
        {
            ReleaseBudget(); // #233: the world first (it names the host in its frames only)
            if (_handle != 0)
            {
                var handle = _handle;
                _handle = 0;
                Check(Fn<Release>("libera_spawnable_host_release")(handle));
            }
        }
        finally
        {
            NativeLibrary.Free(_library);
            _functions.Clear();
            if (_counted) { _counted = false; Interlocked.Decrement(ref _activeOwners); }
        }
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct HostValue { public double X, Y, Z, W; public uint Width, Reserved; }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct HostEvent
    {
        public uint Kind, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
        public ulong Instance;
        public double Time;
        public ulong Seed;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
    }
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct GameEvent
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
        public ulong Instance;
        public uint Port;
        public byte Kind, Width, Color, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public double[] Values;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Position;
        public uint Properties, Reserved2;
        public ulong Effect, InstanceNumber;
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Create(byte[] data, ulong bytes, uint active, ulong memory, uint events, uint budget, out ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int AdvanceHost(ulong handle, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int AdvanceHostBy(ulong handle, double seconds);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int MeshIdentities(ulong handle, byte[]? buffer, uint capacity, out uint bytes, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetMesh(ulong handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string identity, float[] vertices, uint vertexCount,
        uint[] indices, uint indexCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Dispatch(ulong handle, byte[] node);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Force(ulong handle, uint scope, byte[] container, ulong instance);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int NextEvent(ulong handle, out HostEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int NextGameEvent(ulong handle, out GameEvent item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadRootValue(ulong handle, byte[] node, out HostValue value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadChildValue(ulong handle, byte[] container, ulong instance, byte[] node, out HostValue value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Finished(ulong handle, out uint finished);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Release(ulong handle);
}
