using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #526: gives the materials of this camera their values and a black buffer Distortion; LiberaFxRenderTargetPass names the real one
    // when it has drawn it, so that no material can read the picture of the frame before.
    internal sealed class LiberaFxPostProcessValuesPass : ScriptableRenderPass
    {
        const string PassName = "LIBERA FX Post Process Values";
        Camera camera;

        sealed class PassData { public Camera camera; }

        public LiberaFxPostProcessValuesPass()
        {
            renderPassEvent = RenderPassEvent.BeforeRendering;
            profilingSampler = new ProfilingSampler(PassName);
        }

        public void Setup(Camera drawing) => camera = drawing;

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            using (var builder = renderGraph.AddUnsafePass<PassData>(PassName, out var data, profilingSampler))
            {
                data.camera = camera;
                builder.AllowPassCulling(false);
                builder.AllowGlobalStateModification(true);
                builder.SetRenderFunc((PassData pass, UnsafeGraphContext context) =>
                    LiberaFxPostProcessValues.Record(CommandBufferHelpers.GetNativeCommandBuffer(context.cmd), pass.camera, null));
            }
        }
    }
}
