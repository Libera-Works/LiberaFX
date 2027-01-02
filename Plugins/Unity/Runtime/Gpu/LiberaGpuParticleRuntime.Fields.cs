using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The rows of _FieldMappings (Resources/LiberaGpuParticle.compute): the scene depth of the texture slots, which only the engine has, then the
    // Owner Discontinuity (#128), the Emitter Delta (#182) and how the births are spread (#437), as Core's frame gives them for each step.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        // Texture slots of one program, _FlowMap0-3 (liberafx::gpu::kGpuMaxFlowResources; limit gpu-texture-slots).
        internal const int MaxTextureSlots = 4;
        const int FirstFrameRow = MaxTextureSlots * 4, FrameRowCount = 6 + 5 + 8 + 5; // GpuParticle.lsl
        internal const int FieldMappingRowCount = FirstFrameRow + FrameRowCount;
        // Scene Depth slots (W7c): the captured linear depth and effect -> view rows.
        int[] sceneDepthSlots;
        Vector4[] fieldMappings;
        bool fieldMappingsDirty;

        // Without a frame: no discontinuity, and an emitter that stands still.
        internal static Vector4[] NewFieldMappings()
        {
            var rows = new Vector4[FieldMappingRowCount];
            for (var row = 0; row < 4; ++row) rows[FirstFrameRow + 2 + row][row] = rows[FirstFrameRow + 6 + row][row] = rows[FirstFrameRow + 19 + row][row] = 1;
            return rows;
        }

        unsafe void TakeRows(float* frameRows)
        {
            var from = new ReadOnlySpan<Vector4>(frameRows + FirstFrameRow * 4, FrameRowCount);
            var to = fieldMappings.AsSpan(FirstFrameRow);
            if (from.SequenceEqual(to)) return;
            from.CopyTo(to);
            fieldMappingsDirty = true;
        }

        void UploadFieldMappings()
        {
            if (sceneDepthSlots == null && !fieldMappingsDirty || mappingBuffer == null) return;
            if (sceneDepthSlots != null)
            {
                LiberaFxSceneDepth.Want(LiberaFxRenderViewFilter.EffectCamera(LiberaFxRenderViewFilter.Game, transform, NativeDescriptions.ViewDependentPerCamera));
                foreach (var slot in sceneDepthSlots)
                    if (slot < MaxTextureSlots)
                        stepTextures[slot] = LiberaFxSceneDepth.Mapping(effectToWorld * drawRows, fieldMappings, slot * 4) ? LiberaFxSceneDepth.Texture : null;
            }
            fieldMappingsDirty = false;
            mappingBuffer.SetData(fieldMappings);
        }
    }
}
