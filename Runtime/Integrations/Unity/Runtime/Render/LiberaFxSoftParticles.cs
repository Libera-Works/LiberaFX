using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Soft particles (docs/design/soft-particles.md): a Procedural Material with Depth Fade reads the camera depth
    // texture (Resources/LiberaSceneView.hlsl). Once one is bound, every camera tells the shaders whether that
    // texture is there (_LiberaSceneDepthReady). Built-in pipeline: the camera's depth texture is turned on.
    // Scriptable pipelines (URP): ready when the pipeline has published _CameraDepthTexture (the URP asset's or
    // camera's Depth Texture setting); without it Depth Fade is 1 (no fade), never a guess.
    internal static class LiberaFxSoftParticles
    {
        static readonly int ReadyId = Shader.PropertyToID("_LiberaSceneDepthReady");
        static readonly int DepthId = Shader.PropertyToID("_CameraDepthTexture");
        static bool hooked;

        internal const uint DepthFadeKind = 48;

        internal static void Request()
        {
            if (hooked) return;
            hooked = true;
            Camera.onPreRender += Prepare;
            RenderPipelineManager.beginCameraRendering += PrepareScriptable;
        }

        static void PrepareScriptable(ScriptableRenderContext context, Camera camera) => Prepare(camera);

        static void Prepare(Camera camera)
        {
            if (!camera) return;
            bool ready;
            if (GraphicsSettings.currentRenderPipeline == null)
            {
                camera.depthTextureMode |= DepthTextureMode.Depth;
                ready = true;
            }
            else
            {
                ready = Shader.GetGlobalTexture(DepthId) != null;
            }
            Shader.SetGlobalFloat(ReadyId, ready ? 1 : 0);
        }
    }
}
