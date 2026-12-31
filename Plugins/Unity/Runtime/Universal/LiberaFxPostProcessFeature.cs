using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // Render targets and the values of the screen in URP (docs/design/post-process.md §4, #131): add this feature to the URP renderer asset. Per
    // rendering camera it draws the sprites under Render Texture targets into their slots after the transparents (LiberaFxRenderTargetPass) and, in
    // a world with a Controller, sets what the features Libera Fx Screen Material read (LiberaFxPostProcessValuesPass).
    public sealed class LiberaFxPostProcessFeature : ScriptableRendererFeature
    {
        LiberaFxRenderTargetPass targets;
        LiberaFxPostProcessValuesPass values;
        LiberaFxRadialBlurPass blur;

        public override void Create()
        {
            targets = new LiberaFxRenderTargetPass();
            values = new LiberaFxPostProcessValuesPass();
            blur = new LiberaFxRadialBlurPass();
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            if (targets == null)
            {
                return;
            }
            var camera = renderingData.cameraData.camera;
            // GPU sprites in slots build this camera's instances here, before the camera's command buffers run.
            var slots = LiberaFxRenderTargetDraw.Prepare(camera);
            if (slots != null)
            {
                targets.Setup(slots);
                renderer.EnqueuePass(targets);
            }
            if (LiberaFxPostProcessController.For(camera))
            {
                LiberaFxPostProcessValues.Prepare(camera, slots?.Distortion);
                values.Setup(camera);
                renderer.EnqueuePass(values);
                if (LiberaFxPostProcessValues.Blur(camera) is { } places)
                {
                    blur.Setup(places);
                    renderer.EnqueuePass(blur);
                }
                return;
            }
            LiberaFxPostProcessValues.Forget(camera);
            if (slots?.Distortion && Application.isPlaying) LiberaFxPostProcessController.ReportMissing(null);
        }
    }
}
