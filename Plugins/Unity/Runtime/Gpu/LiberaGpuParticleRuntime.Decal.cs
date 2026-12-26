using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #175 GPU Decal Renderer ("builtin:decal", docs/site/decal-renderer.md): after each simulation step the Render Graph
    // runs on the GPU (dead slots write zero rows), the whole output buffer is read back asynchronously (ring of 3, a
    // busy ring skips a frame and never waits), and each finished readback places one URP decal per row with a box
    // (LiberaFxDecalProjectors, shared with the CPU Decal Renderer). Decals follow the particles 2-3 frames late.
    public sealed partial class LiberaGpuParticleRuntime
    {
        const int DecalReadbackRing = 3;
        LiberaFxDecalProjectors decalProjectors;
        float[] decalRows = Array.Empty<float>();
        int decalPending;
        bool decalFresh;

        internal int ActiveDecals => decalProjectors?.ActiveDecals ?? 0;
        internal int DecalReadbacks { get; private set; }
        internal int DecalReadbacksPending => decalPending;
        internal Vector3 DecalPosition(int index) => decalProjectors.DecalPosition(index);
        internal Vector3 DecalSize(int index) => decalProjectors.DecalSize(index);

        // The decal material of a configured builtin:decal program: the card's Engine Material, or null for URP's default.
        internal void ConfigureDecal(LiberaFxPreparedMetaballMaterial prepared,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources, Func<string, uint, Texture> resolveGenerated = null)
        {
            RejectSelectedMutation();
            if (!IsConfigured || !gpuProgram.IsDecal || renderOutputs == null)
                throw new InvalidOperationException("Configure a GPU decal program first.");
            var material = prepared?.engineMaterial ? new LiberaFxMetaballMaterialInstance(prepared, proceduralResources, resolveGenerated) : null;
            ReleaseDecal();
            decalProjectors = new LiberaFxDecalProjectors(transform, gameObject.name, material, gpuProgram.DecalMaxAngle);
        }

        // After a simulation step: place the newest rows that arrived, evaluate this step's and read them back.
        void StepDecals(LiberaGpuParticleResources state, Camera camera)
        {
            if (decalProjectors == null) return;
            PlaceDecals();
            LiberaFxLodViews.WarnDecalCameras(gpuProgram.DecalViewDependent, drawSort, transform); // #285
            var view = LiberaFxRenderViewFilter.EffectCamera(drawSort.renderView, transform, gpuProgram.DecalViewDependent, camera, once: true);
            if (EvaluateRenderGraph(state, view, elapsed, billboardSizeScale, effectToWorld, drawRows))
            {
                state.MarkSubmitted();
                RequestDecalReadback();
            }
        }

        void RequestDecalReadback()
        {
            if (decalPending >= DecalReadbackRing || !SystemInfo.supportsAsyncGPUReadback) return; // never wait
            ++decalPending;
            ++DecalReadbacks;
            AsyncGPUReadback.Request(renderOutputs, DecalReceived);
        }

        void DecalReceived(AsyncGPUReadbackRequest request)
        {
            --decalPending;
            if (decalProjectors == null || request.hasError) return;
            var data = request.GetData<float>();
            if (decalRows.Length != data.Length) decalRows = new float[data.Length];
            data.CopyTo(decalRows);
            decalFresh = true;
        }

        // The newest read-back rows: a zero row (a dead slot) has no size and places nothing.
        void PlaceDecals()
        {
            if (!decalFresh) return;
            decalFresh = false;
            var slots = gpuProgram.decalSlots;
            var stride = gpuProgram.renderStride;
            var rows = decalRows;
            decalProjectors.Begin();
            // #146/#185: decals are scene objects, not per camera: placed while some camera's band draws them.
            if (LiberaFxDecalProjectors.Available && LiberaFxLodViews.DrawnAnywhere(drawSort, transform))
                for (var row = 0; row + stride <= rows.Length; row += stride)
                {
                    var at = row;
                    decalProjectors.AddRow(slot => rows[at + slot], slots[0], slots[1], slots[2], slots[3], slots[4], slots[5],
                        effectToWorld);
                }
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
            decalFresh = false;
        }
    }
}
