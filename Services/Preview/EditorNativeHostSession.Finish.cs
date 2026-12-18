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
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedAt(ulong host, byte[] container, ulong instance, byte[] system, uint index, out ParticleSnapshot particle);
}
