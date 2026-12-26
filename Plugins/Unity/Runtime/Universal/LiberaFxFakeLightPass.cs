using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #150 the fake lights in URP, after the solid things and before the transparent ones. Only a camera that sees a light has this
    // pass, and it needs no renderer feature: it asks for the depth texture itself.
    internal sealed class LiberaFxFakeLightPass : ScriptableRenderPass
    {
        static LiberaFxFakeLightPass pass;

        sealed class PassData
        {
            internal TextureHandle color, depth, samples;
            internal bool many;
            internal LiberaFxFakeLights.View view;
            internal int width, height;
            internal GraphicsFormat format;
            internal Matrix4x4 projection;
        }

        LiberaFxFakeLightPass()
        {
            renderPassEvent = RenderPassEvent.BeforeRenderingTransparents;
            requiresIntermediateTexture = true;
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
            LiberaFxEngineLights.Problem = Problem;
        }

        static string Problem() =>
            GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset asset && asset.additionalLightsRenderingMode == LightRenderingMode.Disabled
                ? "the engine lights of a Light Renderer light nothing, because Additional Lights is off in the URP asset " + asset.name + "." : null;

        static void Begin(ScriptableRenderContext context, Camera camera)
        {
            if (!(GraphicsSettings.currentRenderPipeline is UniversalRenderPipelineAsset) || LiberaFxFakeLights.Prepare(camera) == null) return;
            camera.GetUniversalAdditionalCameraData().scriptableRenderer?.EnqueuePass(pass ??= new LiberaFxFakeLightPass());
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var cameraData = frameData.Get<UniversalCameraData>();
            var resources = frameData.Get<UniversalResourceData>();
            var view = LiberaFxFakeLights.Prepare(cameraData.camera);
            if (view == null || !resources.cameraDepthTexture.IsValid() || resources.isActiveTargetBackBuffer) return;
            using var builder = renderGraph.AddUnsafePass<PassData>("LIBERA FX Fake Lights", out var data);
            var size = cameraData.cameraTargetDescriptor;
            data.color = resources.activeColorTexture;
            data.depth = resources.cameraDepthTexture;
            data.view = view;
            data.many = size.msaaSamples > 1;
            data.samples = resources.activeDepthTexture;
            data.width = size.width;
            data.height = size.height;
            data.format = size.graphicsFormat;
            data.projection = cameraData.GetProjectionMatrix();
            builder.UseTexture(data.color, AccessFlags.ReadWrite);
            builder.UseTexture(data.depth);
            if (data.many) builder.UseTexture(data.samples, AccessFlags.ReadWrite);
            builder.AllowPassCulling(false);
            builder.SetRenderFunc(static (PassData data, UnsafeGraphContext context) =>
                LiberaFxFakeLights.Record(CommandBufferHelpers.GetNativeCommandBuffer(context.cmd), data.view, data.color, data.color, data.depth,
                    data.format, data.width, data.height, data.projection, null, data.many ? data.samples : (RenderTargetIdentifier?)null));
        }
    }
}
