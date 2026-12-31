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

            // #556: whether it has a Radial Blur Renderer, which gives places without any Output Property.
            internal NativeResult HasRadialBlurCards(out bool present)
            {
                var result = Core.HasRadialBlurCards(out var value);
                present = value != 0;
                return result;
            }

            // #556: the places of the radial blur; arguments as above. InsufficientWork: call again with room for count.
            internal NativeResult RadialBlurPoints(double[] cameraToWorld, double[] projection, NativeRadialBlurPoint[] points, out uint count)
            {
                count = 0;
                return cameraToWorld == null || projection == null || points == null
                    ? NativeResult.InvalidArgument : Core.RadialBlurPoints(cameraToWorld, projection, points, (uint)points.Length, out count);
            }
        }
    }
}
