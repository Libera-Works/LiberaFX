using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    /// <summary>Tells LiberaFxPrewarm what URP draws a camera into that has no texture of its own (#579). URP takes the format of a
    /// camera's texture as it is, so the hidden camera must have the one that the game's camera gets: with another format or
    /// another number of samples the driver compiles each program once more when the game shows it.</summary>
    internal static class LiberaFxPrewarmTarget
    {
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        internal static void Begin() => LiberaFxPrewarm.UniversalTarget = Of;

        // As UniversalRenderPipeline.MakeRenderTextureGraphicsFormat, which is internal.
        static (GraphicsFormat, int)? Of(Camera camera)
        {
            if (!(GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset asset)) return null;
            var high = camera.allowHDR && asset.supportsHDR;
            var small = high && !Graphics.preserveFramebufferAlpha && asset.hdrColorBufferPrecision != HDRColorBufferPrecision._64Bits
                && SystemInfo.IsFormatSupported(GraphicsFormat.B10G11R11_UFloatPack32, GraphicsFormatUsage.Blend);
            return (small ? GraphicsFormat.B10G11R11_UFloatPack32 : SystemInfo.GetGraphicsFormat(high ? DefaultFormat.HDR : DefaultFormat.LDR),
                asset.msaaSampleCount);
        }
    }
}
