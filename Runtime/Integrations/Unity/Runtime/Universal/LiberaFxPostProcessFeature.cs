using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #112 Post Process Screens in URP (docs/design/post-process.md §2): add this feature to the URP renderer
    // asset. Per rendering camera it merges every LIBERA FX effect's Screens, applies the block with the shared
    // composite before URP's post-processing, and adds the bloom delta (parameter 14) to URP's Bloom intensity.
    // The Distortion buffer (§1.2) will be produced and read by this same feature.
    public sealed class LiberaFxPostProcessFeature : ScriptableRendererFeature
    {
        LiberaFxPostProcessPass pass;
        LiberaFxPostProcessBloom bloom;

        public override void Create()
        {
            pass = new LiberaFxPostProcessPass();
            bloom = new LiberaFxPostProcessBloom();
        }

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            if (pass == null || !LiberaFxPostProcess.Enabled)
            {
                return;
            }
            var camera = renderingData.cameraData.camera;
            if (!pass.Prepare(camera))
            {
                return;
            }
            bloom.Apply(camera, pass.BloomDelta);
            renderer.EnqueuePass(pass);
        }

        protected override void Dispose(bool disposing)
        {
            bloom?.Dispose();
            bloom = null;
            pass = null;
        }
    }
}
