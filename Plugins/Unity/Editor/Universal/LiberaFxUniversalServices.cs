using UnityEditor;

namespace LiberaFx.Unity.Universal.Editor
{
    /// <summary>In a game the URP passes register themselves at its start; here it is done for edit mode.</summary>
    static class LiberaFxUniversalServices
    {
        [InitializeOnLoadMethod]
        static void Begin()
        {
            LiberaFxCameraDepth.Begin();
            LiberaFxExposurePass.Begin();
            LiberaFxFakeLightPass.Listen();
            LiberaFxFluidDepthPass.Listen();
            LiberaFxSceneDepthPass.Listen();
        }
    }
}
