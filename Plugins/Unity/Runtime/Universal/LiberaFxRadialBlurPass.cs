using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #556 (docs/design/post-process.md §10): after the transparents, the places of the radial blur draw into this camera's buffer, tested against the
    // camera depth texture when one of them asks for it. The material Radial Blur reads both.
    internal sealed class LiberaFxRadialBlurPass : ScriptableRenderPass
    {
        const string PassName = "LIBERA FX Radial Blur Places";
        static readonly int CameraDepthTextureId = Shader.PropertyToID("_CameraDepthTexture");
        LiberaFxRadialBlur blur;

        sealed class PassData
        {
            public LiberaFxRadialBlur blur;
            public TextureHandle depth;
            public bool hasDepth;
        }

        public LiberaFxRadialBlurPass()
        {
            renderPassEvent = RenderPassEvent.AfterRenderingTransparents;
            profilingSampler = new ProfilingSampler(PassName);
        }

        public void Setup(LiberaFxRadialBlur places)
        {
            blur = places;
            ConfigureInput(places.NeedsDepth ? ScriptableRenderPassInput.Depth : ScriptableRenderPassInput.None);
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var resources = frameData.Get<UniversalResourceData>();
            using (var builder = renderGraph.AddUnsafePass<PassData>(PassName, out var data, profilingSampler))
            {
                data.blur = blur;
                data.depth = resources.cameraDepthTexture;
                data.hasDepth = blur.NeedsDepth && data.depth.IsValid();
                if (data.hasDepth)
                {
                    builder.UseTexture(data.depth, AccessFlags.Read);
                    builder.SetGlobalTextureAfterPass(data.depth, CameraDepthTextureId); // for the material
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
                    pass.blur.Draw(commands, pass.hasDepth);
                });
            }
        }
    }
}
