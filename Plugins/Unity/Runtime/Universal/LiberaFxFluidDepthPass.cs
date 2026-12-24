using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #470: the water of a Fluid 3D ends at the solid things of the scene, so it needs the camera's depth picture before the transparent things. This
    // pass draws nothing: it only asks for the picture, so neither the renderer asset nor the URP asset (Depth Texture) needs a change.
    internal sealed class LiberaFxFluidDepthPass : ScriptableRenderPass
    {
        static LiberaFxFluidDepthPass pass;

        LiberaFxFluidDepthPass()
        {
            renderPassEvent = RenderPassEvent.BeforeRenderingTransparents;
            ConfigureInput(ScriptableRenderPassInput.Depth);
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
#endif
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Listen()
        {
            LiberaFxWaterExtent.UniversalDepth = true;
            RenderPipelineManager.beginCameraRendering -= Begin;
            RenderPipelineManager.beginCameraRendering += Begin;
        }

        static void Begin(ScriptableRenderContext context, Camera camera)
        {
            if (!LiberaFxWaterExtent.Used || !(GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset)) return;
            camera.GetUniversalAdditionalCameraData().scriptableRenderer?.EnqueuePass(pass ??= new LiberaFxFluidDepthPass());
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData) { }
    }
}
