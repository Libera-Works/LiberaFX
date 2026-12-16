using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #249 per-view LOD Fade (docs/design/quality-lod.md §8.2.8). Unity submits each frame's render data per camera, so
    // while the cameras that draw a card see different LOD Fades, the card builds one copy of its render data per group
    // of cameras (LiberaFxLodViews.FadeGroups) with that group's value, and each copy's submissions show only to its
    // group (LiberaFxRenderSubmission.fadeGroup). While the cameras agree nothing extra is built.
    internal sealed partial class LiberaFxCpuParticleRenderInstance
    {
        private IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources;
        private Func<string, uint, Texture> resolveGenerated;
        private float metresPerUnit = 1f;
        private readonly List<LiberaFxCpuParticleRenderInstance> fadeCopies = new List<LiberaFxCpuParticleRenderInstance>();

        private bool ReadsLodFade => modelRenderer?.ReadsLodFade ?? metaballRenderer?.ReadsLodFade ?? renderGraph?.ReadsLodFade ?? false;

        public void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId = null, ulong instanceId = 0)
        {
            // Decals are scene objects, not per camera; slot draws are drawn by Libera's own pass.
            var splits = decalRenderer == null && string.IsNullOrEmpty(definition.sort.slot) && ReadsLodFade;
            var groups = splits ? LiberaFxLodViews.FadeGroups(definition.sort, parent) : 1;
            while (fadeCopies.Count > groups - 1)
            {
                fadeCopies[fadeCopies.Count - 1].Dispose();
                fadeCopies.RemoveAt(fadeCopies.Count - 1);
            }
            while (fadeCopies.Count < groups - 1)
                fadeCopies.Add(Create(parent, definition, statistics, proceduralResources, resolveGenerated, metresPerUnit));
            using (LiberaFxLodViews.BuildGroup(groups > 1 ? 0 : -1)) UpdateCore(host, containerId, instanceId);
            SetFadeGroup(groups > 1 ? 0 : -1);
            for (var group = 1; group < groups; ++group)
            {
                var copy = fadeCopies[group - 1];
                using (LiberaFxLodViews.BuildGroup(group)) copy.UpdateCore(host, containerId, instanceId);
                copy.SetFadeGroup(group);
            }
        }

        private void SetFadeGroup(int group)
        {
            if (modelRenderer != null) modelRenderer.FadeGroup = group;
            else if (metaballRenderer?.Submission != null) metaballRenderer.Submission.fadeGroup = group;
            else if (submission != null) submission.fadeGroup = group;
        }
    }
}
