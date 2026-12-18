using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #285 per-camera evaluation of CPU cards (docs/design/camera-views.md, "Per-view evaluation"). Unity submits each
    // frame's render data per camera, so a card that reads the camera builds one copy of its render data per camera that
    // draws it (LiberaFxLodViews.CameraGroups), and each copy's submissions show only to its camera
    // (LiberaFxRenderSubmission.viewGroup). One camera builds nothing extra. LOD Fade needs no copy: the material reads it
    // from the property block of the camera being drawn (LiberaFxLodFade).
    internal sealed partial class LiberaFxCpuParticleRenderInstance
    {
        private IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources;
        private Func<string, uint, Texture> resolveGenerated;
        private float metresPerUnit = 1f;
        private readonly List<LiberaFxCpuParticleRenderInstance> viewCopies = new List<LiberaFxCpuParticleRenderInstance>();

        public void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId = null, ulong instanceId = 0)
        {
            // A sprite or model on the GPU chain runs each copy's Render Graph and sort there; a metaball evaluates its
            // graph and builds its surface again for each camera. Decals are scene objects and a slot is one texture for
            // every camera: neither is split.
            var perCamera = (gpuSprites != null || modelRenderer?.Route == "expanded" || metaballRenderer != null) &&
                string.IsNullOrEmpty(definition.sort.slot) &&
                (definition.viewDependent & NativeDescriptions.ViewDependentPerCamera) != 0;
            var groups = perCamera ? LiberaFxLodViews.CameraGroups(definition.sort, parent) : 1;
            while (viewCopies.Count > groups - 1)
            {
                viewCopies[viewCopies.Count - 1].Dispose();
                viewCopies.RemoveAt(viewCopies.Count - 1);
            }
            while (viewCopies.Count < groups - 1)
                viewCopies.Add(Create(parent, definition, statistics, proceduralResources, resolveGenerated, metresPerUnit));
            UpdateView(groups > 1 ? 0 : -1, host, containerId, instanceId);
            for (var group = 1; group < groups; ++group)
                viewCopies[group - 1].UpdateView(group, host, containerId, instanceId);
        }

        // The camera group this copy is built for (-1: every camera).
        private int viewGroup = -1;

        private void UpdateView(int group, NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            viewGroup = group;
            using (LiberaFxLodViews.BuildGroup(group)) UpdateCore(host, containerId, instanceId);
            if (modelRenderer != null) modelRenderer.ViewGroup = group;
            else if (metaballRenderer?.Submission != null) metaballRenderer.Submission.viewGroup = group;
            else if (submission != null) submission.viewGroup = group;
        }
    }
}
