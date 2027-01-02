using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // A model's copies in one Mesh (LiberaFxCpuModelExpansion) and the draws of it: a submission per material slot. A CPU Model Renderer
    // that draws itself has one, and so has a batch of several effects' models (#332, LiberaFxCpuSpriteBatches).
    internal sealed class LiberaFxCpuModelCopies : IDisposable
    {
        internal readonly LiberaFxCpuModelExpansion expansion;
        private LiberaFxCpuModelRenderer maker; // whose materials and values the submissions have
        private Mesh drawn;
        private LiberaFxDrawPropertyState[] states = Array.Empty<LiberaFxDrawPropertyState>();
        internal LiberaFxRenderSubmission[] Submissions { get; private set; } = Array.Empty<LiberaFxRenderSubmission>();

        internal LiberaFxCpuModelCopies(Mesh model, bool carriesRow, LiberaFxVertexAnimation movement = null) =>
            expansion = new LiberaFxCpuModelExpansion(model, carriesRow, movement);

        // After Expand: the copies with the materials and this frame's values of renderer. rows: the instance values, null without any.
        internal void Show(LiberaFxCpuModelRenderer renderer, Matrix4x4 effectToWorld, ComputeBuffer instances, LiberaFxParameterRows rows, int viewGroup)
        {
            if (drawn != expansion.Mesh || !ReferenceEquals(maker, renderer)) // the Mesh grew, or another effect is the first of the batch
            {
                Release();
                (drawn, maker) = (expansion.Mesh, renderer);
                var slots = Math.Min(renderer.Materials.Count, expansion.SubmeshCount);
                Submissions = new LiberaFxRenderSubmission[slots];
                states = new LiberaFxDrawPropertyState[slots];
                for (var slot = 0; slot < slots; ++slot) (Submissions[slot], states[slot]) = renderer.MakeSubmission(slot, drawn);
            }
            for (var slot = 0; slot < states.Length; ++slot)
            {
                renderer.SetFrame(states[slot], slot);
                if (rows != null)
                {
                    states[slot].SetBuffer(LiberaFxMaterialParameters.BufferId, rows.Buffer);
                    states[slot].SetVector(LiberaFxMaterialParameters.LayoutId, rows.Layout(true));
                    states[slot].SetBuffer(LiberaFxMaterialParameters.ModelInstancesId, instances); // #403
                }
                var submission = Submissions[slot];
                submission.layer = renderer.Parent.gameObject.layer;
                submission.SetMatrix(Matrix4x4.identity); // the copies are in Unity world; worldBounds = the Mesh box
                submission.effectToWorld = effectToWorld;
                submission.viewGroup = viewGroup;
                submission.enabled = true;
            }
        }

        internal void Hide()
        {
            foreach (var submission in Submissions) submission.enabled = false;
        }

        private void Release()
        {
            foreach (var submission in Submissions) submission.Dispose();
            Submissions = Array.Empty<LiberaFxRenderSubmission>();
            states = Array.Empty<LiberaFxDrawPropertyState>();
        }

        public void Dispose()
        {
            Release();
            expansion.Dispose();
        }
    }
}
