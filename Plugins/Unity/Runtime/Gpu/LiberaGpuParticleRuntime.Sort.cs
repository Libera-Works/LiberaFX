using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #168 per-particle sort of a GPU Sprite / Model renderer (docs/design/particle-sort.md): after the Render Graph,
    // the shader SDK's gpu-particle-sort kernels (Resources/LiberaGpuParticleSort.compute) write one (key, slot) per
    // entry of a power-of-two table and sort it with a bitonic network; the instance kernels then draw slot Order[rank].y
    // at rank. Without a Sort Mode the instance kernels get a one-entry Order and draw slot = rank. Mirrors Unreal's
    // LiberaGpuParticleSort.cpp and Godot's LiberaFxGodotGpuSort.cpp.
    public sealed partial class LiberaGpuParticleRuntime
    {
        static readonly int SortParticleLayoutId = Shader.PropertyToID("_ParticleLayout"), SortKeysId = Shader.PropertyToID("_Keys"), SortInfoId = Shader.PropertyToID("_Info"),
            SortPassId = Shader.PropertyToID("_Pass"), SortCameraId = Shader.PropertyToID("_Camera"),
            OrderId = Shader.PropertyToID("_Order"), DrawnSlotsId = Shader.PropertyToID("_DrawnSlots"),
            MaterialSlotsId = Shader.PropertyToID("_LiberaSpriteSlots"), MaterialSortedId = Shader.PropertyToID("_LiberaSpriteSorted"),
            SortPlanId = Shader.PropertyToID("_Plan"), SortDigitsId = Shader.PropertyToID("_Digits"), SortCountsId = Shader.PropertyToID("_Counts");
        internal const int SortPlanWords = 528;
        ComputeShader sortKernel;
        ComputeBuffer sortOrder;
        int sortSize;
        // #226 Cells / Buckets (particle-sort-methods.md): Core's plan each frame, each slot's digit and the counts.
        ComputeBuffer sortPlan, sortDigits, sortCounts;
        int sortDigitCount;
        readonly uint[] sortPlanWords = new uint[SortPlanWords];
        readonly double[] sortView = new double[16];
        readonly Vector4[] sortCamera = new Vector4[2];

        internal bool IsSorted => sortSize > 0;

        // The table for the program's Sort Mode (gpuProgram.SortMode), made on first use and again when the capacity changes.
        void EnsureSort()
        {
            var size = gpuProgram.SortMode != 0 && program.capacity > 1 ? TableSize(program.capacity) : 0;
            if (sortOrder != null && size == sortSize) return;
            ReleaseSort();
            sortSize = size;
            sortOrder = new ComputeBuffer(Math.Max(1, sortSize), 8);
            sortOrder.SetData(new uint[Math.Max(1, sortSize) * 2]);
            if (sortSize == 0) return;
            sortDigitCount = 0;
            if (gpuProgram.SortMethod != 0 && gpuProgram.SortBox)
            {
                var digits = gpuProgram.SortMethod == 1 ? gpuProgram.SortResolution * gpuProgram.SortResolution * gpuProgram.SortResolution
                    : gpuProgram.SortResolution;
                if (digits > 0 && digits <= 512)
                {
                    sortDigitCount = (int)digits;
                    sortPlan = new ComputeBuffer(SortPlanWords, 4);
                    sortDigits = new ComputeBuffer(program.capacity, 4);
                    sortCounts = new ComputeBuffer((sortDigitCount + 1) * (SortBlocks(program.capacity) + 2), 4);
                }
            }
            var source = Resources.Load<ComputeShader>("LiberaGpuParticleSort");
            if (source == null || !source.HasKernel("Keys") || !source.HasKernel("Step") || !source.HasKernel("Scatter"))
                throw new InvalidOperationException("The GPU particle sort shader is missing from Resources.");
            sortKernel = LiberaComputeClone.Of(source);
        }

        internal static int SortBlocks(int capacity) => (capacity + 255) / 256;

        internal static int TableSize(int capacity)
        {
            var size = 1;
            while (size < capacity) size <<= 1;
            return size;
        }

        // After EvaluateRenderGraph: sorts the slots of state for the Render View in renderRows 0-3 (rows of the effect-space
        // camera matrix: columns Right, Up, Forward, Position). Returns the Order buffer the instance kernels read.
        ComputeBuffer DispatchSort(LiberaGpuParticleResources state)
        {
            EnsureSort();
            if (sortSize == 0) return sortOrder;
            var position = gpuProgram.IsModel ? gpuProgram.modelSlots[0] : gpuProgram.renderSlots[0];
            sortCamera[0] = new Vector4(renderRows[0].w, renderRows[1].w, renderRows[2].w, 0);
            sortCamera[1] = new Vector4(renderRows[0].z, renderRows[1].z, renderRows[2].z, 0);
            var digits = 0;
            if (sortDigitCount > 0 && TryPlan()) digits = sortDigitCount;
            RecordSort(sortKernel, DrawParticles(state), renderOutputs, sortOrder, program.capacity, gpuProgram.renderStride, position,
                gpuProgram.SortMode, sortSize, sortCamera, digits, sortPlan, sortDigits, sortCounts, DrawBase(state));
            return sortOrder;
        }

        // #226 Core's plan for this frame over the renderer's Fixed box (effect space), uploaded to sortPlan.
        unsafe bool TryPlan()
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) sortView[row * 4 + column] = renderRows[row][column];
            fixed (double* view = sortView)
            fixed (double* centre = gpuProgram.sortBoxCenter)
            fixed (double* extent = gpuProgram.sortBoxExtent)
            fixed (uint* plan = sortPlanWords)
                if (Native.libera_gpu_particle_sort_plan(gpuProgram.SortMode, gpuProgram.SortMethod, gpuProgram.SortResolution, view,
                        centre, extent, plan) != NativeResult.Ok || plan[1] != (uint)sortDigitCount)
                    return false;
            sortPlan.SetData(sortPlanWords);
            return true;
        }

        internal static void RecordSort(ComputeShader kernel, ComputeBuffer particles, ComputeBuffer outputs, ComputeBuffer order,
            int capacity, int stride, int positionOffset, uint mode, int size, Vector4[] camera, int digits = 0,
            ComputeBuffer plan = null, ComputeBuffer digitBuffer = null, ComputeBuffer counts = null, int particleBase = 0,
            uint particleLayout = 0)
        {
            kernel.SetInt(SortParticleLayoutId, (int)particleLayout); // #394: which rows the particles have
            kernel.SetInt(ParticleBaseId, particleBase); // #278: a pool slot's first particle
            if (digits > 0)
            {
                // #226 the Cells / Buckets counting sort: Clear, Digits, Offsets, Bases, Scatter (Pass.x = blocks).
                var blocks = SortBlocks(capacity);
                var names = new[] { "Clear", "Digits", "Offsets", "Bases", "Scatter" };
                var kernels = new int[names.Length];
                for (var index = 0; index < names.Length; ++index)
                {
                    kernels[index] = kernel.FindKernel(names[index]);
                    kernel.SetBuffer(kernels[index], ParticlesId, particles);
                    kernel.SetBuffer(kernels[index], OutputsId, outputs);
                    kernel.SetBuffer(kernels[index], SortKeysId, order);
                    kernel.SetBuffer(kernels[index], SortPlanId, plan);
                    kernel.SetBuffer(kernels[index], SortDigitsId, digitBuffer);
                    kernel.SetBuffer(kernels[index], SortCountsId, counts);
                }
                kernel.SetInt(CapacityId, capacity);
                kernel.SetInts(SortInfoId, stride, positionOffset, (int)mode, size);
                kernel.SetVectorArray(SortCameraId, camera);
                kernel.SetInts(SortPassId, blocks, 0, 0, 0);
                int Groups(int threads) => Math.Max(1, (threads + 63) / 64);
                kernel.Dispatch(kernels[0], Groups(Math.Max((digits + 1) * (blocks + 2), size)), 1, 1);
                kernel.Dispatch(kernels[1], Groups(capacity), 1, 1);
                kernel.Dispatch(kernels[2], Groups(digits + 1), 1, 1);
                kernel.Dispatch(kernels[3], 1, 1, 1);
                kernel.Dispatch(kernels[4], Groups(capacity), 1, 1);
                return;
            }
            var keys = kernel.FindKernel("Keys");
            var step = kernel.FindKernel("Step");
            foreach (var index in new[] { keys, step })
            {
                kernel.SetBuffer(index, ParticlesId, particles);
                kernel.SetBuffer(index, OutputsId, outputs);
                kernel.SetBuffer(index, SortKeysId, order);
            }
            kernel.SetInt(CapacityId, capacity);
            kernel.SetInts(SortInfoId, stride, positionOffset, (int)mode, size);
            kernel.SetVectorArray(SortCameraId, camera);
            var groups = (size + 63) / 64;
            kernel.SetInts(SortPassId, 0, 0, 0, 0);
            kernel.Dispatch(keys, groups, 1, 1);
            // log2(N)(log2(N)+1)/2 compare-exchange passes of the bitonic network.
            for (var k = 2; k <= size; k <<= 1)
                for (var j = k >> 1; j > 0; j >>= 1)
                {
                    kernel.SetInts(SortPassId, j, k, 0, 0);
                    kernel.Dispatch(step, groups, 1, 1);
                }
        }

        /// <summary>
        /// Verification only (#175): one case of gpu-particle-sort.json through the production sort passes. particles
        /// holds 20 words per slot (LiberaParticle); camera is position xyz then forward xyz. Returns the slots in
        /// draw order.
        /// </summary>
        public static uint[] RunSortForVerification(LiberaGpuParticle[] particles, float[] outputs, float[] camera, int capacity, int stride,
            int positionOffset, uint mode, uint[] plan = null)
        {
            var source = Resources.Load<ComputeShader>("LiberaGpuParticleSort");
            if (source == null) throw new InvalidOperationException("The GPU particle sort shader is missing from Resources.");
            var kernel = LiberaComputeClone.Of(source);
            var size = TableSize(capacity);
            var particleBuffer = LiberaGpuLayout.NewParticles(capacity);
            var outputBuffer = new ComputeBuffer(Math.Max(1, outputs.Length), 4);
            var order = new ComputeBuffer(size, 8);
            // #226 a Cells / Buckets case brings Core's plan (528 words).
            var digits = plan != null && plan.Length == SortPlanWords && plan[0] != 0 ? (int)plan[1] : 0;
            var planBuffer = digits > 0 ? new ComputeBuffer(SortPlanWords, 4) : null;
            var digitBuffer = digits > 0 ? new ComputeBuffer(capacity, 4) : null;
            var countBuffer = digits > 0 ? new ComputeBuffer((digits + 1) * (SortBlocks(capacity) + 2), 4) : null;
            try
            {
                planBuffer?.SetData(plan);
                particleBuffer.SetData(particles);
                outputBuffer.SetData(outputs);
                order.SetData(new uint[size * 2]);
                RecordSort(kernel, particleBuffer, outputBuffer, order, capacity, stride, positionOffset, mode, size,
                    new[] { new Vector4(camera[0], camera[1], camera[2], 0), new Vector4(camera[3], camera[4], camera[5], 0) },
                    digits, planBuffer, digitBuffer, countBuffer);
                var table = new uint[size * 2];
                order.GetData(table);
                var slots = new System.Collections.Generic.List<uint>();
                for (var rank = 0; rank < size; ++rank)
                    if (table[rank * 2 + 1] < capacity) slots.Add(table[rank * 2 + 1]);
                return slots.ToArray();
            }
            finally
            {
                particleBuffer.Release();
                outputBuffer.Release();
                order.Release();
                planBuffer?.Release();
                digitBuffer?.Release();
                countBuffer?.Release();
                DestroyOwnedObject(kernel);
            }
        }

        void ReleaseSort()
        {
            sortOrder?.Release();
            sortOrder = null;
            sortPlan?.Release();
            sortDigits?.Release();
            sortCounts?.Release();
            sortPlan = sortDigits = sortCounts = null;
            sortDigitCount = 0;
            if (sortKernel != null) DestroyOwnedObject(sortKernel);
            sortKernel = null;
            sortSize = 0;
        }
    }
}
