using UnityEngine;

namespace LiberaFx.Unity
{
    // #168 per-particle sort of a GPU Sprite / Model renderer (docs/design/particle-sort.md): after the Render Graph, Core's list (#574,
    // LiberaGpuWork) sorts one (key, slot) per entry of a power-of-two table; the instance kernels then draw slot Order[rank].y at rank.
    // Without a Sort Mode the instance kernels get a one-entry Order and draw slot = rank.
    public sealed partial class LiberaGpuParticleRuntime
    {
        static readonly int OrderId = Shader.PropertyToID("_Order"), DrawnSlotsId = Shader.PropertyToID("_DrawnSlots"),
            MaterialSlotsId = Shader.PropertyToID("_LiberaSpriteSlots"), MaterialSortedId = Shader.PropertyToID("_LiberaSpriteSorted");
        readonly LiberaGpuKeptBuffers sortBuffers = new LiberaGpuKeptBuffers();
        ComputeBuffer noOrder;

        internal bool IsSorted => sortBuffers.Order != null;
        // What the instance kernels read, after the sort.
        ComputeBuffer SortOrder => sortBuffers.Order ?? (noOrder ??= new ComputeBuffer(1, 8));

        // Asks for this renderer's sort in the next LiberaGpuWork.Run, for the Render View in renderRows 0-3 (rows of the effect-space camera
        // matrix: columns Right, Up, Forward, Position).
        void AddSort(LiberaGpuParticleResources state)
        {
            sortBuffers.Order = null;
            if (gpuProgram.SortMode == 0) return;
            ref var sort = ref LiberaGpuWork.AddSort(sortBuffers, DrawParticles(state), renderOutputs);
            sort.count = (uint)program.capacity;
            sort.particleBase = (uint)DrawBase(state);
            sort.outputStride = (uint)gpuProgram.renderStride;
            sort.positionSlot = (uint)(gpuProgram.IsModel ? gpuProgram.modelSlots[0] : gpuProgram.renderSlots[0]);
            sort.mode = gpuProgram.SortMode;
            sort.method = gpuProgram.SortMethod;
            sort.resolution = gpuProgram.SortResolution;
            var view = Matrix4x4.identity;
            for (var row = 0; row < 4; ++row) view.SetRow(row, renderRows[row]);
            sort.SetView(view);
            if (gpuProgram.SortBox) sort.SetBox(gpuProgram.sortBoxCenter, gpuProgram.sortBoxExtent);
        }

        // The sort of this renderer alone.
        ComputeBuffer DispatchSort(LiberaGpuParticleResources state)
        {
            AddSort(state);
            LiberaGpuWork.Run();
            return SortOrder;
        }

        void ReleaseSort()
        {
            sortBuffers.Dispose();
            noOrder?.Release();
            noOrder = null;
        }
    }
}
