using System.Runtime.InteropServices;

namespace LiberaFx.Services.Preview;

public sealed partial class EditorNativeHostSession
{
    /// <summary>#290: what Finish State nodes read now: is finishing, seconds since Finish, progress.</summary>
    public (bool Finishing, double Time, double Progress) ReadFinishState()
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        var values = new double[3];
        Check(Fn<FinishState>("libera_spawnable_host_finish_state")(_handle, values));
        return (values[0] != 0, values[1], values[2]);
    }

    /// <summary>The positions of a root CPU Particle's live particles.</summary>
    internal IReadOnlyList<float[]> CpuParticlePositions(Guid system)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        Check(Fn<ScopedCount>("libera_spawnable_host_scoped_cpu_particle_count")(_handle, new byte[16], 0, Id(system), out var count));
        var result = new float[count][];
        for (uint index = 0; index < count; index++)
        {
            Check(Fn<ScopedAt>("libera_spawnable_host_scoped_cpu_particle_at")(_handle, new byte[16], 0, Id(system), index, out var particle));
            result[index] = particle.Position;
        }
        return result;
    }

    /// <summary>The live CPU particles' positions (effect axes, metres, from the effect's origin), of one system in one scope
    /// (<see cref="Guid.Empty"/> and 0: the root); empty when that scope has no such system.</summary>
    internal List<double[]> CpuParticlePositions(Guid container, ulong instance, Guid system) =>
        [.. CpuParticles(container, instance, system).Select(values => values[..3])];

    /// <summary>The same particles with all that identifies and draws them: id, position (3), colour (4), size (2).</summary>
    internal List<double[]> CpuParticleRecords(Guid container, ulong instance, Guid system) => ReadCpuParticles(container, instance, system,
        values => [BitConverter.ToUInt64(System.Runtime.InteropServices.MemoryMarshal.AsBytes(values)), .. values[2..11].ToArray().Select(value => (double)value)]);

    /// <summary>The same particles with their colour: position (3), colour (4).</summary>
    internal List<double[]> CpuParticles(Guid container, ulong instance, Guid system) => ReadCpuParticles(container, instance, system,
        values => [.. values[2..9].ToArray().Select(value => (double)value)]);

    private delegate double[] Particle(ReadOnlySpan<float> snapshot);

    private List<double[]> ReadCpuParticles(Guid container, ulong instance, Guid system, Particle one)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        const int page = 256, stride = 12; // floats of a LiberaCpuParticleSnapshot; the position is at 2
        var values = new float[page * stride];
        var result = new List<double[]>();
        for (var read = (uint)page; read == page;)
        {
            if (Fn<ScopedRead>("libera_spawnable_host_scoped_cpu_particle_read")(_handle, Id(container), instance, Id(system), (uint)result.Count,
                    values, 0, page, out read) != 0) return result;
            for (var index = 0; index < read; index++)
                result.Add(one(values.AsSpan(index * stride, stride)));
        }
        return result;
    }

    /// <summary>Where the owner stands before the first step: a 3x4, row by row (the translation at 3, 7 and 11). The effect's
    /// origin is the world's, so a particle's position is where it is in the world; or, <paramref name="atOwner"/>, the owner's
    /// place as in an engine: positions count from there, and so do the Fields.</summary>
    internal void StartAt(double[] rows, bool atOwner = false)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (!atOwner) Check(Fn<SetOrigin>("libera_spawnable_host_set_origin")(_handle, new double[3]));
        Check(Fn<SetOwner>("libera_spawnable_host_set_owner_matrix")(_handle, rows));
    }

    // LiberaCpuParticleSnapshot: id, float position[3], color[4], size[2], reserved (48 bytes).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct ParticleSnapshot
    {
        public ulong Id;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public float[] Position;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 7)] public float[] ColorAndSize;
        public float Reserved;
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FinishHost(ulong handle, double seconds);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FinishState(ulong handle, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedCount(ulong host, byte[] container, ulong instance, byte[] system, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedRead(ulong host, byte[] container, ulong instance, byte[] system, uint first, [Out] float[] particles, nint timings, uint capacity, out uint written);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOrigin(ulong host, double[] position);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] rows);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedAt(ulong host, byte[] container, ulong instance, byte[] system, uint index, out ParticleSnapshot particle);
}
