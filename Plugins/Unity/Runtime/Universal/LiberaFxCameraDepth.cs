using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    /// <summary>Tells LiberaFxSoftParticles whether a camera has a depth texture. Asked for in every picture: read here and not
    /// through reflection, which makes an object for each answer (#388).</summary>
    internal static class LiberaFxCameraDepth
    {
#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
#endif
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Begin() => LiberaFxSoftParticles.UniversalDepthTexture = Of;

        static bool? Of(Camera camera)
        {
            if (!(GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset asset)) return null;
            return camera.TryGetComponent<UniversalAdditionalCameraData>(out var data) ? data.requiresDepthTexture : asset.supportsCameraDepthTexture;
        }
    }
}
