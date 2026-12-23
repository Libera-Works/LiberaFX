using System.Runtime.InteropServices;

namespace LiberaFx.Services.Preview;

// What an engine tells the host about its GPU Field sources (Fields.h); the preview has none itself, the tests play an engine.
public sealed partial class EditorNativeHostSession
{
    internal enum FieldSource : uint { GpuPoints = 0, Fluid = 1, ParticleGrid = 2 }

    /// <summary>GPU points with tags, xyz each in effect space; no tags: the source goes.</summary>
    internal void SetGpuFieldSource(uint source, string[] tags, params double[] points) =>
        Check(Fn<SetGpuPoints>("libera_spawnable_host_set_gpu_field_source")(Host, source, tags, (uint)tags.Length, points,
            [.. Enumerable.Range(1, points.Length / 3).Select(id => (ulong)id)], (uint)(points.Length / 3)));

    /// <summary>A fluid's grid with one value for every cell (velocity and density); no tags: the source goes.</summary>
    internal void SetFluidFieldSource(uint source, string[] tags, double[] boxMin, double[] boxSize, float[] cell) =>
        Check(Fn<SetFluid>("libera_spawnable_host_set_fluid_field_source")(Host, source, tags, (uint)tags.Length,
            [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1], boxMin, boxSize, [2, 1, 1], [.. cell, .. cell]));

    /// <summary>A Particle Field's grid (4 fixed-point words a cell); null: the source goes.</summary>
    internal void SetParticleFieldSource(uint source, uint field, uint[] dims, uint[]? cells) =>
        Check(Fn<SetGrid>("libera_spawnable_host_set_particle_field_source")(Host, source, field, dims, cells));

    /// <summary>#377: whose a source is; the LiberaResult.</summary>
    internal int SetFieldSourceScope(FieldSource kind, uint source, Guid container, ulong instance) =>
        Fn<SetSourceScope>("libera_spawnable_host_set_field_source_scope")(Host, (uint)kind, source, Id(container), instance);

    /// <summary>#377: where the Fields that a scope reads stand; the LiberaResult.</summary>
    internal int FieldOrigin(Guid container, ulong instance, double[] origin) =>
        Fn<ReadFieldOrigin>("libera_spawnable_host_field_origin")(Host, Id(container), instance, origin);

    internal ulong Host
    {
        get
        {
            ObjectDisposedException.ThrowIf(_disposed, this);
            return _handle;
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetGpuPoints(ulong host, uint source, [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags,
        uint tagCount, double[] points, ulong[] ids, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetFluid(ulong host, uint source, [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags,
        uint tagCount, double[] domainToEffect, double[] boxMin, double[] boxSize, uint[] dims, float[] cells);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetGrid(ulong host, uint source, uint field, uint[] dims, uint[]? cells);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSourceScope(ulong host, uint kind, uint source, byte[] container, ulong instance);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadFieldOrigin(ulong host, byte[] container, ulong instance, [Out] double[] origin);
}
