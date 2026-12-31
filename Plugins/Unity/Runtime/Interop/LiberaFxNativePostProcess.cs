namespace LiberaFx.Unity
{
    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            // #526 (docs/design/post-process.md §3): what this host asks of each module, for one
            // drawing camera. cameraToWorld: 16 lanes, row-major, host convention (columns Right, Up, Forward,
            // Position); projection (#124): mode 0 perspective / 1 orthographic, vertical FOV in radians or
            // orthographic height in Unity units, aspect = width / height, near in Unity units. Writes at most
            // entries.Length entries; count is the number the host has (InsufficientWork when entries is too small).
            internal NativeResult PostProcessModules(double[] cameraToWorld, double[] projection, NativePostProcessModule[] entries, out uint count)
            {
                count = 0;
                return cameraToWorld == null || projection == null || entries == null
                    ? NativeResult.InvalidArgument : Core.PostProcessModules(cameraToWorld, projection, entries, (uint)entries.Length, out count);
            }
        }
    }
}
