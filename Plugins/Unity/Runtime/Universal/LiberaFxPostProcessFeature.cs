using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #112 Post Process Screens and render targets in URP (docs/design/post-process.md §2, §2.1): add this feature to
    // the URP renderer asset. Per rendering camera it draws the sprites under Render Texture targets into their slots
    // after the transparents (LiberaFxRenderTargetPass), merges every LIBERA FX effect's Screens, applies the block and
    // the Distortion slot with the shared composite before URP's post-processing, and adds the bloom delta
    // (parameter 14) to URP's Bloom intensity.
    public sealed class LiberaFxPostProcessFeature : ScriptableRendererFeature
    {
        LiberaFxRenderTargetPass targets;
        LiberaFxPostProcessPass pass;
        LiberaFxPostProcessBloom bloom;
        LiberaFxPostProcessValuesPass values;

        public override void Create()
        {
            targets = new LiberaFxRenderTargetPass();
            pass = new LiberaFxPostProcessPass();
            bloom = new LiberaFxPostProcessBloom();
            values = new LiberaFxPostProcessValuesPass();
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            if (pass == null)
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
            // #526: with a Controller the features Libera Fx Screen Material change the screen, and the pass below stays quiet.
            if (LiberaFxPostProcessController.For(camera))
            {
                LiberaFxPostProcessValues.Prepare(camera, slots?.Distortion);
                values.Setup(camera);
                renderer.EnqueuePass(values);
                return;
            }
            LiberaFxPostProcessValues.Forget(camera);
            if (!LiberaFxPostProcess.Enabled)
            {
                return;
            }
            var screens = pass.Prepare(camera, slots?.Distortion);
            if (!screens && slots?.Distortion == null)
            {
                return;
            }
            if (screens)
            {
                bloom.Apply(camera, pass.BloomDelta);
            }
            renderer.EnqueuePass(pass);
        }

        protected override void Dispose(bool disposing)
        {
            bloom?.Dispose();
            pass?.Dispose();
            bloom = null;
            pass = null;
            targets = null;
        }
    }
}
