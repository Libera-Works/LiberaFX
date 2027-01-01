using UnityEngine;

namespace LiberaFx.Unity
{
    // #168 per-particle sort of a GPU Sprite / Model renderer (docs/design/particle-sort.md): after the Render Graph, Core's list (#574,
    // LiberaGpuWork) sorts one (key, slot) per entry of a power-of-two table; the instance kernels then draw slot Order[rank].y at rank.
    // Without a Sort Mode they draw slot = rank.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        static readonly int MaterialSlotsId = Shader.PropertyToID("_LiberaSpriteSlots"), MaterialSortedId = Shader.PropertyToID("_LiberaSpriteSorted");
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // of the Render Graph, the sort, the instances and the material parameters

        internal bool IsSorted => work.Order != null;

        // Asks for this renderer's sort in the next LiberaGpuWork.Run, for the Render View (the effect-space camera matrix: columns Right,
        // Up, Forward, Position).
        void AddSort(LiberaGpuParticleResources state)
        {
            if (gpuProgram.SortMode == 0) return;
            ref var sort = ref LiberaGpuWork.AddSort(work, DrawParticles(state));
            sort.count = (uint)program.capacity;
            sort.particleBase = (uint)DrawBase(state);
            sort.particleLayout = program.particleLayout;
            sort.outputStride = (uint)gpuProgram.renderStride;
            sort.positionSlot = (uint)(gpuProgram.IsModel ? gpuProgram.modelSlots[0] : gpuProgram.renderSlots[0]);
            sort.mode = gpuProgram.SortMode;
            sort.method = gpuProgram.SortMethod;
            sort.resolution = gpuProgram.SortResolution;
            sort.SetView(renderView);
            if (gpuProgram.SortBox) sort.SetBox(gpuProgram.sortBoxCenter, gpuProgram.sortBoxExtent);
        }

        void ReleaseSort() => work.Dispose();
    }
}
