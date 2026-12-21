using System;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #112 Post Process parameter 14 (bloom intensity delta) on URP's own Bloom: added to the camera's resolved
    // volume stack before URP's post-processing reads it, and restored when the camera finishes rendering, so the
    // volumes' own values never accumulate the delta (also with Volume Update Mode = Via Scripting).
    internal sealed class LiberaFxPostProcessBloom : IDisposable
    {
        Bloom changed;
        float original;
        bool hooked;

        public void Apply(Camera camera, float delta)
        {
            Restore();
            if (!camera || delta == 0 || float.IsNaN(delta) || float.IsInfinity(delta))
            {
                return;
            }
            var stack = camera.TryGetComponent<UniversalAdditionalCameraData>(out var extra) && extra.volumeStack != null
                ? extra.volumeStack
                : VolumeManager.instance.stack;
            var bloom = stack?.GetComponent<Bloom>();
            if (bloom == null)
            {
                return;
            }
            original = bloom.intensity.value;
            bloom.intensity.value = Mathf.Max(0, original + delta);
            changed = bloom;
            if (!hooked)
            {
                RenderPipelineManager.endCameraRendering += Ended;
                hooked = true;
            }
        }

        void Ended(ScriptableRenderContext context, Camera camera)
        {
            Restore();
        }

        public void Restore()
        {
            if (changed == null)
            {
                return;
            }
            changed.intensity.value = original;
            changed = null;
        }

        public void Dispose()
        {
            Restore();
            if (hooked)
            {
                RenderPipelineManager.endCameraRendering -= Ended;
                hooked = false;
            }
        }
    }
}
