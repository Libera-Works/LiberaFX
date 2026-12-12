using System.Runtime.InteropServices;

// The native LiberaCpuParticleSnapshot (#144 stage 4): a u64 id, then float position[3], color[4], size[2] and one
// reserved float, 48 bytes. Lanes 0..8 are position x/y/z, colour r/g/b/a and size x/y.
internal static class CpuParticleSnapshotLayout
{
    public const int Size = 48;

    public static double Lane(IntPtr snapshot, int lane) =>
        BitConverter.Int32BitsToSingle(Marshal.ReadInt32(snapshot, 8 + lane * 4));

    public static double Lane(byte[] snapshots, int index, int lane) =>
        BitConverter.ToSingle(snapshots, index * Size + 8 + lane * 4);
}
