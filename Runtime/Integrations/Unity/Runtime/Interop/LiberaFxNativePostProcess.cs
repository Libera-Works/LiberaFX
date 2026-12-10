namespace LiberaFx.Unity
{
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // #112 Post Process (docs/design/post-process.md §2): this host's root Post Process Screens for one
            // drawing camera. cameraToWorld: 16 lanes, row-major, host convention (as libera_render_graph_set_view);
            // fovY in radians; aspect = width / height. Writes at most entries.Length entries; count is the number
            // the host has (InsufficientWork when entries is too small, nothing written).
            internal NativeResult PostProcessEntries(double[] cameraToWorld, double fovY, double aspect,
                NativePostProcessEntry[] entries, out uint count)
            {
                count = 0;
                if (cameraToWorld == null || cameraToWorld.Length != 16 || entries == null)
                {
                    return NativeResult.InvalidArgument;
                }
                fixed (double* camera = cameraToWorld)
                fixed (NativePostProcessEntry* items = entries)
                {
                    return Native.libera_spawnable_host_post_process_entries(Alive, camera, fovY, aspect, items,
                        (uint)entries.Length, out count);
                }
            }
        }
    }
}
