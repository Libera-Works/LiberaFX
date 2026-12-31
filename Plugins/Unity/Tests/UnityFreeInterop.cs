#if NET8_0
// LiberaFx.InteropTests compiles the interop sources without Unity. These members live in files that need UnityEngine
// (LiberaFxWorkerThreads.cs, LiberaFxNativeOrigin.cs ...); the contracts only need them to exist (#305).
namespace LiberaFx.Unity
{
    internal static class LiberaFxWorkerThreads
    {
        internal static ulong Handle => 0;   // no worker threads: the host advances on the calling thread
    }

    internal static class LiberaFxProjectShaders { internal static object Current => null; } // no project
    internal sealed class LiberaFxLodLevels { internal LiberaFxLodLevels(System.IntPtr handle, int defaultTier) { } }
    internal struct LiberaGpuParticle { } // LiberaGpuLayout.generated.cs

    public sealed unsafe partial class NativeInstance
    {
        public partial class NativeSpawnableHostBase
        {
            private void InvalidateOrigin() { }
        }
    }
}
#endif
