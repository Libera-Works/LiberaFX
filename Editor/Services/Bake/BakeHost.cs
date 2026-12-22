using System.Runtime.InteropServices;

namespace LiberaFx.Services.Bake;

/// <summary>Samples a World Field of an effect run headless to a time (bakes, tools and tests).</summary>
public static class FieldSampler
{
    /// <summary>8 doubles per effect-space position (BakeHost.SampleStride): force xyz, influence, distance, direction xyz.</summary>
    public static double[] Sample(LiberaFx.Models.Graph.GraphSnapshot graph, string fieldName, double seconds, double[] positions, string nativeLibrary)
    {
        var table = LiberaFx.Converter.Cpu.WorldFieldTable.Extract(graph);
        var field = table.Find(fieldName);
        if (field < 0) throw new InvalidDataException($"'{fieldName}' is not a World Field of this effect.");
        var package = LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(graph));
        using var native = new BakeHost(nativeLibrary);
        var host = native.Create(package);
        try
        {
            native.RunTo(host, seconds);
            return native.Sample(host, (uint)field, positions);
        }
        finally { native.Release(host); }
    }
}

/// <summary>#110: a headless native host for baking (the effect runs at fixed steps from time 0).</summary>
internal sealed class BakeHost : IDisposable
{
    private readonly IntPtr _library;
    public BakeHost(string path) => _library = NativeLibrary.Load(path);
    private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

    public ulong Create(byte[] package, uint eventCapacity = 4096)
    {
        Check(Export<CreateHost>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 256UL * 1024 * 1024, eventCapacity, 10000, out var host), "create");
        return host;
    }
    public int Advance(ulong host, double time, double delta)
    {
        var advance = Export<AdvanceHost>("libera_spawnable_host_advance");
        var result = advance(host, time, delta);
        if (result != 6 /* QueueRejected: events wait to be read (#376); a bake has no use for them */) return result;
        var notices = Export<NextEvent>("libera_spawnable_host_next_event");
        var signals = Export<NextEvent>("libera_spawnable_host_next_game_io_event");
        var item = new byte[512]; // larger than either event
        while (notices(host, item, out var has) == 0 && has != 0) { }
        while (signals(host, item, out var has) == 0 && has != 0) { }
        return advance(host, time, delta);
    }
    /// <summary>Runs from time 0 to <paramref name="seconds"/> at 1/<paramref name="stepsPerSecond"/> s steps.</summary>
    public void RunTo(ulong host, double seconds, int stepsPerSecond = 60)
    {
        Check(Advance(host, 0, 0), "start");
        var steps = (int)Math.Round(seconds * stepsPerSecond);
        for (var step = 1; step <= steps; step++)
            Check(Advance(host, step / (double)stepsPerSecond, 1.0 / stepsPerSecond), "step");
    }
    public void Release(ulong host) => Export<ReleaseHost>("libera_spawnable_host_release")(host);
    public (int[] Dims, double Cell, float[] Values) Grid(ulong host, uint field)
    {
        var read = Export<ReadGrid>("libera_spawnable_host_world_field_grid");
        var dims = new uint[3];
        var status = read(host, field, dims, out var cell, null, 0, out var count);
        if (status == 7 /* NotReady */)
            throw new InvalidDataException("The field was never stepped: nothing in the effect reads it. Let a particle system read it while baking.");
        Check(status, "grid");
        var values = new float[count];
        Check(read(host, field, dims, out cell, values, count, out count), "grid");
        return (dims.Select(axis => (int)axis).ToArray(), cell, values);
    }
    /// <summary>World Field `field` at effect-space positions after the last advance: 8 doubles each — force xyz,
    /// influence, distance, direction xyz (an SDF Field's signed distance and outward normal).</summary>
    public const int SampleStride = 8;
    public double[] Sample(ulong host, uint field, double[] positions)
    {
        var output = new double[positions.Length / 3 * SampleStride];
        var status = Export<SampleField>("libera_spawnable_host_world_field_sample")(host, field, positions, (ulong)(positions.Length / 3), output);
        if (status == 7 /* NotReady */)
            throw new InvalidDataException("The World Fields were never evaluated: nothing in the effect reads a Field. Let a particle system read it while baking.");
        Check(status, "sample");
        return output;
    }
    /// <summary>#110: Point Set `index` (package order) as built now: 12 floats a point, the primitive kind and indices.</summary>
    public (float[] Points, BakeFile.Primitive Primitive, uint[] Indices) FreezePointSet(ulong host, uint index, string name)
    {
        var freeze = Export<FreezeSet>("libera_spawnable_host_point_set_freeze");
        var status = freeze(host, index, null, 0, out var floats, null, 0, out var count, out var primitive);
        if (status == 1 /* InvalidArgument */) throw new InvalidDataException($"Point Set '{name}' cannot be frozen (a curve, or not in the package: let something read it).");
        if (status != 0 && status != 4 /* InsufficientWork */) Check(status, "freeze");
        var points = new float[floats];
        var indices = new uint[count];
        Check(freeze(host, index, points, floats, out floats, indices, count, out count, out primitive), "freeze");
        return (points, (BakeFile.Primitive)primitive, indices);
    }
    public void Check(int status, string step)
    {
        if (status != 0) throw new InvalidDataException($"Baking failed at {step} (native result {status}).");
    }
    public void Dispose() => NativeLibrary.Free(_library);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, byte[] item, out uint has);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceHost(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseHost(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FreezeSet(ulong host, uint index, float[]? points, ulong capacity, out ulong floats, uint[]? indices, ulong indexCapacity, out ulong count, out uint primitive);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SampleField(ulong host, uint field, double[] positions, ulong count, double[] output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadGrid(ulong host, uint field, uint[] dims, out double cell, float[]? values, ulong capacity, out ulong count);
}
