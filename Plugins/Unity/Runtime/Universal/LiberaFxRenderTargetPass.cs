using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #112 render targets in URP (docs/design/post-process.md §2.1): after the transparents, the renderers under Render
    // Texture targets draw into their slots' per-camera textures (LiberaFxRenderTargetDraw), depth-tested against
    // the camera depth texture (requested through ConfigureInput when a drawn slot uses its depth test). The slot
    // textures are not render graph resources: the pass records them with the camera's native command buffer.
    internal sealed class LiberaFxRenderTargetPass : ScriptableRenderPass
    {
        const string PassName = "LIBERA FX Render Targets";
        static readonly int CameraDepthTextureId = Shader.PropertyToID("_CameraDepthTexture");
        LiberaFxRenderTargetFrame frame;

        sealed class PassData
        {
            public LiberaFxRenderTargetFrame frame;
            public TextureHandle depth;
            public bool hasDepth;
        }

        public LiberaFxRenderTargetPass()
        {
            renderPassEvent = RenderPassEvent.AfterRenderingTransparents;
            profilingSampler = new ProfilingSampler(PassName);
        }

        // This camera's slot passes (LiberaFxRenderTargetDraw.Prepare), recorded by the next RecordRenderGraph.
        public void Setup(LiberaFxRenderTargetFrame slots)
        {
            frame = slots;
            ConfigureInput(slots.NeedsDepth ? ScriptableRenderPassInput.Depth : ScriptableRenderPassInput.None);
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            if (frame == null)
            {
                return;
            }
            var resources = frameData.Get<UniversalResourceData>();
            using (var builder = renderGraph.AddUnsafePass<PassData>(PassName, out var data, profilingSampler))
            {
                data.frame = frame;
                data.depth = resources.cameraDepthTexture;
                data.hasDepth = frame.NeedsDepth && data.depth.IsValid();
                if (data.hasDepth)
                {
                    builder.UseTexture(data.depth, AccessFlags.Read);
                }
                builder.AllowPassCulling(false);
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc((PassData pass, UnsafeGraphContext context) =>
                {
                    var commands = CommandBufferHelpers.GetNativeCommandBuffer(context.cmd);
                    if (pass.hasDepth)
                    {
                        RTHandle depth = pass.depth;
                        commands.SetGlobalTexture(CameraDepthTextureId, depth);
                    }
                    LiberaFxRenderTargetDraw.Record(commands, pass.frame, pass.hasDepth);
                    if (pass.frame.Distortion) LiberaFxPostProcessValues.RecordBuffer(commands, pass.frame.Distortion); // #526
                });
            }
            frame = null;
        }
    }
}
