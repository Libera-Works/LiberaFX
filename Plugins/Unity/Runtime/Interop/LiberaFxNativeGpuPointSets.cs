namespace LiberaFx.Unity
{
    public sealed unsafe partial class NativeInstance
    {
        // Core's CPU twin of GpuPointSetParticles (gpu_point_set::publishParticles): the region the kernels write for
        // `slots` GPU particles with every row, kept to `points`. Tests compare the GPU's region with it word for word.
        // #175: events = the Event Points kinds when `particles` is a system's Events buffer (2 x capacity copies).
        internal static NativeResult ReferencePointSetParticles(LiberaGpuParticle[] particles, uint points, out uint[] region,
            uint events = 0)
        {
            region = System.Array.Empty<uint>();
            if (particles == null) return NativeResult.InvalidArgument;
            fixed (LiberaGpuParticle* source = particles)
            {
                var result = LiberaNative.libera_gpu_point_set_reference_particles((System.IntPtr)source, (uint)particles.Length, points, events, null, 0, out var words);
                if (result != NativeResult.Ok) return result;
                region = new uint[words];
                fixed (uint* output = region)
                    return LiberaNative.libera_gpu_point_set_reference_particles((System.IntPtr)source, (uint)particles.Length, points, events, output, words, out words);
            }
        }

        // Core's CPU twin of GpuPointSetTopology (gpu_point_set::publishTopology): GpuTopology points (12 floats each),
        // `built` of them, the segment starts and segmentCount of them, kept to pointLimit / primitiveLimit.
        internal static NativeResult ReferencePointSetTopology(float[] points, uint built, uint[] segments, uint segmentCount,
            uint pointLimit, uint primitiveLimit, out uint[] region)
        {
            region = System.Array.Empty<uint>();
            if (points == null || segments == null || points.Length % 12 != 0) return NativeResult.InvalidArgument;
            var pointCapacity = (uint)(points.Length / 12);
            fixed (float* source = points)
            fixed (uint* starts = segments)
            {
                var result = LiberaNative.libera_gpu_point_set_reference_topology(source, built, pointCapacity, starts, segmentCount,
                    pointLimit, primitiveLimit, null, 0, out var words);
                if (result != NativeResult.Ok) return result;
                region = new uint[words];
                fixed (uint* output = region)
                    return LiberaNative.libera_gpu_point_set_reference_topology(source, built, pointCapacity, starts, segmentCount,
                        pointLimit, primitiveLimit, output, words, out words);
            }
        }
    }
}
