using System.Reflection;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // Soft particles (docs/design/soft-particles.md): a Procedural Material with Depth Fade reads the camera depth
    // texture (Resources/LiberaSceneView.hlsl). Once one is bound, every camera tells the shaders whether that
    // texture is there (_LiberaSceneDepthReady). Built-in pipeline: the camera's depth texture is turned on.
    // URP: ready when the camera's Depth Texture setting (camera override, else the URP asset's) is on; other
    // scriptable pipelines: when _CameraDepthTexture is bound. Without it Depth Fade is 1 (no fade), never a guess.
    internal static class LiberaFxSoftParticles
    {
        static readonly int ReadyId = Shader.PropertyToID("_LiberaSceneDepthReady");
        static readonly int DepthId = Shader.PropertyToID("_CameraDepthTexture");
        static bool hooked;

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
                ready = ScriptableDepthTexture(camera) ?? Shader.GetGlobalTexture(DepthId) != null;
            }
            Shader.SetGlobalFloat(ReadyId, ready ? 1 : 0);
        }

        /// <summary>Whether this camera's depth texture is there without asking for it (the smoke and fire of a Fluid 3D, #470).</summary>
        internal static bool HasDepth(Camera camera) => GraphicsSettings.currentRenderPipeline == null
            ? (camera.depthTextureMode & DepthTextureMode.Depth) != 0
            : ScriptableDepthTexture(camera) ?? Shader.GetGlobalTexture(DepthId) != null;

        // URP: the camera's Depth Texture setting (its UniversalAdditionalCameraData, which falls back to the URP
        // asset's), read through reflection (this assembly does not reference URP). At beginCameraRendering the
        // render graph has not published _CameraDepthTexture yet, so the global texture alone said "not ready" and
        // soft particles never faded under URP (#175 visual check). Null when the pipeline is not URP.
        static bool? ScriptableDepthTexture(Camera camera)
        {
            var asset = GraphicsSettings.currentRenderPipeline;
            if (asset == null) return null;
            var assetType = asset.GetType();
            if (assetType != pipelineType)
            {
                pipelineType = assetType;
                pipelineDepth = assetType.GetProperty("supportsCameraDepthTexture", BindingFlags.Public | BindingFlags.Instance);
                cameraDataType = assetType.Assembly.GetType("UnityEngine.Rendering.Universal.UniversalAdditionalCameraData");
                cameraDepth = cameraDataType?.GetProperty("requiresDepthTexture", BindingFlags.Public | BindingFlags.Instance);
            }
            if (cameraDataType != null && cameraDepth != null && camera.TryGetComponent(cameraDataType, out var data))
                return (bool)cameraDepth.GetValue(data);
            if (pipelineDepth != null) return (bool)pipelineDepth.GetValue(asset);
            return null;
        }

        static System.Type pipelineType, cameraDataType;
        static PropertyInfo pipelineDepth, cameraDepth;
    }
}
