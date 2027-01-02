using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #351 (docs/design/vertex-animation.md): a Vertex Animation. The Render Graph places the particles on the CPU, then the
    // vertex expansion writes every particle's copy of the model at its own place in the animation: one draw for all of them, and
    // the depth and normal passes see the same vertices as the picture.
    internal sealed partial class LiberaFxCpuModelRenderer
    {
        private Vector4[] movingRows = Array.Empty<Vector4>(); // 4 per copy, as the GPU chain's instances: Unity world rows, colour
        private ComputeBuffer movingBuffer;

        private void DrawMoving(int total, Matrix4x4 effectToWorld, Matrix4x4 meshToEffect, LiberaModelVelocity moving, bool putElsewhere)
        {
            if (movingRows.Length < total * LiberaGpuLayout.InstanceRows)
                movingRows = new Vector4[Mathf.NextPowerOfTwo(Math.Max(16, total)) * LiberaGpuLayout.InstanceRows];
            Vector3 low = Vector3.positiveInfinity, high = Vector3.negativeInfinity;
            var box = movement.bounds;
            moving?.Begin(total);
            for (var rank = 0; rank < total; ++rank)
            {
                var index = (int)drawOrder[rank];
                if (renderParticles[index].id == 0)
                    throw new InvalidOperationException("Could not read a live CPU particle snapshot.");
                var row = index * renderGraph.Stride;
                var world = effectToWorld * LocalAt(row) * meshToEffect;
                if (index == 0) (firstLocal, worldMatrix) = (LocalAt(row), world);
                moving?.Set(rank, index, renderParticles[index].age, world);
                Vector3 middle = world.MultiplyPoint3x4(box.center), reach = default;
                for (var axis = 0; axis < 3; ++axis)
                {
                    var line = world.GetRow(axis);
                    movingRows[rank * LiberaGpuLayout.InstanceRows + LiberaGpuLayout.InstanceTransform0 + axis] = line;
                    reach[axis] = Mathf.Abs(line.x) * box.extents.x + Mathf.Abs(line.y) * box.extents.y + Mathf.Abs(line.z) * box.extents.z +
                        parameterRows.Reach(rank);
                }
                movingRows[rank * LiberaGpuLayout.InstanceRows + LiberaGpuLayout.InstanceColor] = ColorAt(row);
                low = Vector3.Min(low, middle - reach);
                high = Vector3.Max(high, middle + reach);
            }
            var bounds = new Bounds();
            if (total > 0)
            {
                bounds.SetMinMax(low, high);
                if (movingBuffer == null || movingBuffer.count < movingRows.Length)
                {
                    movingBuffer?.Release();
                    movingBuffer = new ComputeBuffer(movingRows.Length, LiberaGpuLayout.RowStride);
                }
                movingBuffer.SetData(movingRows, 0, 0, total * LiberaGpuLayout.InstanceRows);
            }
            if (total > 0) expansion.Expand(movingBuffer, total, bounds, parameterRows.Buffer, parameterRows.Blocks, parameterRows.AnimationBlock);
            else expansion.Expand(null, 0, bounds); // no particle was born yet, so there are no rows either
            AcquireGpuSubmissions();
            if (moving != null) // the model itself, moved by the shader as the expansion moves its copies
            {
                moving.End(total, putElsewhere);
                moving.Submit(parent, definition.sort, mesh, materials, null, bounds, effectToWorld, parameterRows);
                moving.ViewGroup = viewGroup;
            }
            for (var slot = 0; slot < gpuSubmissions.Length; ++slot)
            {
                var submission = gpuSubmissions[slot];
                submission.enabled = total > 0;
                if (total == 0) continue;
                gpuStates[slot].SetBuffer(LiberaFxMaterialParameters.BufferId, parameterRows.Buffer);
                gpuStates[slot].SetVector(LiberaFxMaterialParameters.LayoutId, parameterRows.Layout(true));
                if (pixelMaterial != null) gpuStates[slot].SetFragment(pixelMaterial);
                SetDrivenInputs(gpuStates[slot], slot);
                submission.layer = parent.gameObject.layer;
                submission.SetMatrix(Matrix4x4.identity); // the copies are in Unity world; worldBounds = the Mesh box
                submission.effectToWorld = effectToWorld;
                submission.viewGroup = viewGroup;
                liveSubmissions.Add(submission);
            }
            ActiveParticles = total;
        }
    }
}
