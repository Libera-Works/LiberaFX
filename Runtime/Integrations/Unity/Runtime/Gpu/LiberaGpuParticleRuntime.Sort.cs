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
        static readonly int SortKeysId = Shader.PropertyToID("_Keys"), SortInfoId = Shader.PropertyToID("_Info"),
            SortPassId = Shader.PropertyToID("_Pass"), SortCameraId = Shader.PropertyToID("_Camera"),
            OrderId = Shader.PropertyToID("_Order"), DrawnSlotsId = Shader.PropertyToID("_DrawnSlots"),
            MaterialSlotsId = Shader.PropertyToID("_LiberaSpriteSlots"), MaterialSortedId = Shader.PropertyToID("_LiberaSpriteSorted");
        ComputeShader sortKernel;
        ComputeBuffer sortOrder;
        int sortSize;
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
            var source = Resources.Load<ComputeShader>("LiberaGpuParticleSort");
            if (source == null || !source.HasKernel("Keys") || !source.HasKernel("Step"))
                throw new InvalidOperationException("The GPU particle sort shader is missing from Resources.");
            sortKernel = Instantiate(source);
        }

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
            RecordSort(sortKernel, state.particles, renderOutputs, sortOrder, program.capacity, gpuProgram.renderStride, position,
                gpuProgram.SortMode, sortSize, sortCamera);
            return sortOrder;
        }

        static void RecordSort(ComputeShader kernel, ComputeBuffer particles, ComputeBuffer outputs, ComputeBuffer order,
            int capacity, int stride, int positionOffset, uint mode, int size, Vector4[] camera)
        {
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
        /// holds 20 words per slot (LiberaSortParticle); camera is position xyz then forward xyz. Returns the slots in
        /// draw order.
        /// </summary>
        public static uint[] RunSortForVerification(uint[] particles, float[] outputs, float[] camera, int capacity, int stride,
            int positionOffset, uint mode)
        {
            var source = Resources.Load<ComputeShader>("LiberaGpuParticleSort");
            if (source == null) throw new InvalidOperationException("The GPU particle sort shader is missing from Resources.");
            var kernel = Instantiate(source);
            var size = TableSize(capacity);
            var particleBuffer = new ComputeBuffer(capacity, 80);
            var outputBuffer = new ComputeBuffer(Math.Max(1, outputs.Length), 4);
            var order = new ComputeBuffer(size, 8);
            try
            {
                particleBuffer.SetData(particles);
                outputBuffer.SetData(outputs);
                order.SetData(new uint[size * 2]);
                RecordSort(kernel, particleBuffer, outputBuffer, order, capacity, stride, positionOffset, mode, size,
                    new[] { new Vector4(camera[0], camera[1], camera[2], 0), new Vector4(camera[3], camera[4], camera[5], 0) });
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
                DestroyOwnedObject(kernel);
            }
        }

        void ReleaseSort()
        {
            sortOrder?.Release();
            sortOrder = null;
            if (sortKernel != null) DestroyOwnedObject(sortKernel);
            sortKernel = null;
            sortSize = 0;
        }
    }
}
