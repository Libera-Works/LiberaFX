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

        // #485: a card that built nothing in this frame, because no camera saw it, and what it would have been built from. The
        // first camera that sees it builds it before it draws (LiberaFxRenderSubmission.DrawForCamera), also while the effect is paused.
        private NativeInstance.NativeSpawnableHostBase postponedHost;
        private byte[] postponedContainer;
        private ulong postponedInstance;
        internal bool Postponed => postponedHost != null;

        internal void Postpone(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            (postponedHost, postponedContainer, postponedInstance) = (host, containerId, instanceId);
            lateViews.Clear();
            MarkPostponed(this);
        }

        // On every submission that can bring the card into view; a further camera's copies bring back the whole card.
        private void MarkPostponed(LiberaFxCpuParticleRenderInstance card)
        {
            if (modelRenderer != null) foreach (var item in modelRenderer.Submissions) item.postponed = card;
            else if (metaballRenderer != null) { if (metaballRenderer.Submission != null) metaballRenderer.Submission.postponed = card; }
            else if (submission != null) submission.postponed = card;
            foreach (var copy in viewCopies) copy.MarkPostponed(card);
        }

        internal void ForgetPostponed()
        {
            if (postponedHost == null) return;
            (postponedHost, postponedContainer) = (null, null);
            lateViews.Clear();
            MarkPostponed(null);
        }

        private readonly LiberaFxLateViews lateViews = new LiberaFxLateViews();
        private bool ReadsCamera => (definition.viewDependent & NativeDescriptions.ViewDependentPerCamera) != 0;

        public bool NeedsBuild(Camera camera) =>
            !lateViews.Built || lateViews.IsOther(camera, LiberaFxLodViews.IsBuiltFor(camera, definition.sort, parent));

        public void BuildPostponed(Camera camera)
        {
            var (host, container, instance) = (postponedHost, postponedContainer, postponedInstance);
            ForgetPostponed();
            if (host == null || disposed || !parent || host.HandleOrZero == 0) return;
            Update(host, container, instance);
            if (!ReadsCamera) return;
            Postpone(host, container, instance); // another view of this frame builds it again
            lateViews.Build(camera);
        }

        public void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId = null, ulong instanceId = 0)
        {
            ForgetPostponed();
            // A sprite or model on the GPU chain runs each copy's Render Graph and sort there; a metaball evaluates its
            // graph and builds its surface again for each camera. Decals are scene objects and a slot is one texture for
            // every camera: neither is split.
            var perCamera = (gpuSprites != null || modelRenderer?.Route == "expanded" || metaballRenderer != null) &&
                string.IsNullOrEmpty(definition.sort.slot) &&
                ReadsCamera;
            var groups = perCamera ? LiberaFxLodViews.CameraGroups(definition.sort, parent) : 1;
            while (viewCopies.Count > groups - 1)
            {
                viewCopies[viewCopies.Count - 1].Dispose();
                viewCopies.RemoveAt(viewCopies.Count - 1);
            }
            while (viewCopies.Count < groups - 1)
            {
                var copy = Create(parent, definition, statistics, proceduralResources, resolveGenerated, metresPerUnit);
                copy.particleSource = this;
                if (copy.modelRenderer != null) copy.modelRenderer.ParticleSource = modelRenderer;
                if (copy.metaballRenderer != null) copy.metaballRenderer.ParticleSource = metaballRenderer;
                viewCopies.Add(copy);
            }
            UpdateView(groups > 1 ? 0 : -1, host, containerId, instanceId);
            for (var group = 1; group < groups; ++group)
                viewCopies[group - 1].UpdateView(group, host, containerId, instanceId);
        }

        // #303: a camera's copy draws the particles the card itself read just before (Update builds group 0 first), so a
        // second camera reads nothing again. Null: the card itself, which reads. Nothing writes into the arrays after.
        private LiberaFxCpuParticleRenderInstance particleSource;

        /// <summary>Tests (#303): the particles read from the simulation since the start, all cards.</summary>
        internal static long ParticleReads;

        // Every live particle's Render Graph inputs; the arrays grow to total.
        internal static void ReadParticles(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId,
            byte[] nodeId, int total, ref NativeRenderParticle[] particles, ref double[] custom, int customStride)
        {
            LiberaFxReusedArrays.Grow(ref particles, total);
            LiberaFxReusedArrays.Grow(ref custom, checked(total * customStride));
            for (var first = 0; first < total; first += 256)
            {
                var chunk = Math.Min(256, total - first);
                var result = host.CpuParticleReadRender(containerId, instanceId, nodeId, (uint)first, particles, first, chunk,
                    custom, (uint)customStride, out var written);
                if (result != NativeResult.Ok || written != chunk)
                    throw new InvalidOperationException("Could not read CPU particle Render Graph inputs: " + result);
            }
            ParticleReads += total;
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
