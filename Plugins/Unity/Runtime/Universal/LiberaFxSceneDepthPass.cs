using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // Scene Depth in URP (docs/design/world-layers.md W7c): linearizes the depth texture of the camera that LiberaFxSceneDepth
    // captures. When URP's render graph ends, it puts a black picture in place of _CameraDepthTexture, so this has to be a
    // pass of the camera. It adds itself, so neither the renderer asset nor the URP asset (Depth Texture) needs a change.
    internal sealed class LiberaFxSceneDepthPass : ScriptableRenderPass
    {
        const string PassName = "LIBERA FX Scene Depth";
        static LiberaFxSceneDepthPass pass;

        sealed class PassData
        {
            public UniversalCameraData camera;
            public TextureHandle depth;
        }

        LiberaFxSceneDepthPass()
        {
            // After the depth copy, also when the renderer asset has it after the transparents.
            renderPassEvent = RenderPassEvent.BeforeRenderingPostProcessing;
            profilingSampler = new ProfilingSampler(PassName);
            ConfigureInput(ScriptableRenderPassInput.Depth);
        }

#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
#endif
        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Listen()
        {
            RenderPipelineManager.beginCameraRendering -= Begin;
            RenderPipelineManager.beginCameraRendering += Begin;
        }

        static void Begin(ScriptableRenderContext context, Camera camera)
        {
            if (!LiberaFxSceneDepth.Captures(camera) || !(GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset)) return;
            camera.GetUniversalAdditionalCameraData().scriptableRenderer?.EnqueuePass(pass ??= new LiberaFxSceneDepthPass());
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var depth = frameData.Get<UniversalResourceData>().cameraDepthTexture;
            if (!depth.IsValid()) return;
            using var builder = renderGraph.AddUnsafePass<PassData>(PassName, out var data, profilingSampler);
            data.camera = frameData.Get<UniversalCameraData>();
            data.depth = depth;
            builder.UseTexture(depth, AccessFlags.Read);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc((PassData own, UnsafeGraphContext context) =>
            {
                var size = own.camera.cameraTargetDescriptor; // with the render scale
                LiberaFxSceneDepth.Record(CommandBufferHelpers.GetNativeCommandBuffer(context.cmd), own.depth, own.camera.camera,
                    size.width, size.height, own.camera.IsHandleYFlipped(own.depth));
            });
        }
    }
}
