using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.Universal;

// Nothing in a game names this assembly, unless a renderer has the feature of LiberaFxPostProcessFeature: its passes register themselves
// (RuntimeInitializeOnLoadMethod). Without this line Unity's linker leaves such an assembly out of a built game.
[assembly: UnityEngine.Scripting.AlwaysLinkAssembly]
[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("LiberaFx.Unity.Universal.Editor")]

namespace LiberaFx.Unity.Universal
{
    // #284: URP multiplies a camera's finished light by the Post Exposure of its Color Adjustments. Materials that take the
    // exposure out again (the Procedural Material's Exposure Compensation, LiberaParams/Exposure.hlsl; fluids and GPU ribbons
    // without a material) read that number
    // from _LiberaExposure. It needs no renderer feature. The camera's volumes are known only while it renders, so a pass
    // reads them; it adds nothing to the render graph. URP submits each camera by itself, so each one has its own value.
    internal sealed class LiberaFxExposurePass : ScriptableRenderPass
    {
        static readonly int ExposureId = Shader.PropertyToID("_LiberaExposure");
        static LiberaFxExposurePass pass;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        internal static void Begin()
        {
            RenderPipelineManager.beginCameraRendering -= Enqueue;
            RenderPipelineManager.beginCameraRendering += Enqueue;
            RenderPipelineManager.endCameraRendering -= Forget;
            RenderPipelineManager.endCameraRendering += Forget;
        }

        // The global value outlives URP: the built-in pipeline would go on with the last camera's exposure.
        static void Forget(ScriptableRenderContext context, Camera camera) => Shader.SetGlobalFloat(ExposureId, 1);

        static void Enqueue(ScriptableRenderContext context, Camera camera)
        {
            Shader.SetGlobalFloat(ExposureId, 1);
            var renderer = camera.TryGetComponent<UniversalAdditionalCameraData>(out var data)
                ? data.scriptableRenderer
                : UniversalRenderPipeline.asset ? UniversalRenderPipeline.asset.scriptableRenderer : null;
            renderer?.EnqueuePass(pass ??= new LiberaFxExposurePass { renderPassEvent = RenderPassEvent.BeforeRendering });
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            var stops = 0f;
            if (frameData.Get<UniversalCameraData>().postProcessEnabled)
            {
                var adjustments = VolumeManager.instance.stack?.GetComponent<ColorAdjustments>();
                if (adjustments) stops = adjustments.postExposure.value;
            }
            Shader.SetGlobalFloat(ExposureId, Mathf.Pow(2, stops));
        }
    }
}
