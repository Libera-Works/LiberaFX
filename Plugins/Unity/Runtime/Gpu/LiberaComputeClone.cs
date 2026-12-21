using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Each user of a package ComputeShader dispatches a copy of its own, so that its buffers and constants stay apart.
    /// In the Editor a kernel compiles when it is first used, and Unity caches a copy's kernels apart from the asset's: a
    /// project that only ever used copies compiled each kernel for Play mode and again for its player build (minutes for
    /// the GPU particle kernel). A copy made after the asset's kernels are loaded takes them over, so they load here first,
    /// and Play mode, player builds and the shader warm-up share one compile. A player holds compiled kernels only.
    /// </summary>
    static class LiberaComputeClone
    {
        internal static ComputeShader Of(ComputeShader source)
        {
#if UNITY_EDITOR
            // IsSupported compiles a missing kernel and waits for it; it is false past the last kernel.
            if (source)
                for (var kernel = 0; source.IsSupported(kernel); ++kernel) { }
#endif
            return Object.Instantiate(source);
        }
    }
}
