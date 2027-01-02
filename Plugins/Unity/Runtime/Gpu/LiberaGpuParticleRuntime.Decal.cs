using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #175 GPU Decal Renderer ("builtin:decal", docs/site/decal-renderer.md): after each simulation step the Render Graph
    // runs on the GPU (dead slots write zero rows), the whole output buffer is read back asynchronously (LiberaGpuRowsReadback:
    // while three are on their way a frame is left out), and each finished readback places one URP decal per row with a box
    // (LiberaFxDecalProjectors, shared with the CPU Decal Renderer). Decals follow the particles 2-3 frames late.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        LiberaFxDecalProjectors decalProjectors;
        LiberaGpuRowsReadback decalReadback;

        internal int ActiveDecals => decalProjectors?.ActiveDecals ?? 0;
        internal Vector3 DecalPosition(int index) => decalProjectors.DecalPosition(index);
        internal Vector3 DecalSize(int index) => decalProjectors.DecalSize(index);

        // The decal material of a configured builtin:decal program: the card's Engine Material, or null for URP's default.
        internal void ConfigureDecal(LiberaFxPreparedMetaballMaterial prepared, LiberaFxDrawSort sort,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, Func<string, uint, Texture> resolveGenerated = null)
        {
            if (!IsConfigured || !gpuProgram.IsDecal)
                throw new InvalidOperationException("Configure a GPU decal program first.");
            var material = prepared?.engineMaterial ? new LiberaFxMetaballMaterialInstance(prepared, proceduralResources, resolveGenerated) : null;
            ReleaseDecal();
            decalProjectors = new LiberaFxDecalProjectors(transform, nodeId, material, gpuProgram.DecalMaxAngle, (sort ?? LiberaFxDrawSort.None).DecalOrder);
            decalReadback = new LiberaGpuRowsReadback(program.capacity * gpuProgram.renderStride);
        }

        // After a simulation step: place the newest rows that arrived, evaluate this step's and read them back.
        unsafe void StepDecals(LiberaGpuParticleResources state, Camera camera)
        {
            if (decalProjectors == null) return;
            PlaceDecals();
            LiberaFxLodViews.WarnDecalCameras(gpuProgram.DecalViewDependent, drawSort, transform); // #285
            if (!decalReadback.Ask(null, out var tag)) return;
            var view = LiberaFxRenderViewFilter.EffectCamera(drawSort.renderView, transform, gpuProgram.DecalViewDependent, camera, once: true);
            if (!EvaluateRenderGraph(state, view))
            {
                LiberaGpuCopies.Lost(tag);
                return;
            }
            state.MarkSubmitted();
            decalReadback.Copy(work.Rows, tag);
        }

        // The newest read-back rows: a zero row (a dead slot) has no size and places nothing.
        void PlaceDecals()
        {
            if (!decalReadback.Consume()) return;
            var slots = gpuProgram.decalSlots;
            var stride = gpuProgram.renderStride;
            var rows = decalReadback.rows;
            decalProjectors.Begin();
            // #146/#185: decals are scene objects, not per camera: placed while some camera's band draws them.
            if (LiberaFxDecalProjectors.Available && LiberaFxLodViews.DrawnAnywhere(drawSort, transform))
                decalProjectors.AddRows(rows, rows.Length / stride, stride, slots, effectToWorld);
            decalProjectors.End();
        }

        // Tests: waits for the readbacks in flight, then places the newest rows.
        internal void FlushDecalsForVerification()
        {
            AsyncGPUReadback.WaitAllRequests();
            PlaceDecals();
        }

        void ReleaseDecal()
        {
            decalProjectors?.Dispose();
            decalProjectors = null;
            decalReadback?.Dispose();
            decalReadback = null;
        }
    }
}
