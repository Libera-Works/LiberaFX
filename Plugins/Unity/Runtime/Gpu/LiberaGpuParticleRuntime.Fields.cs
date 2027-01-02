using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The rows of _FieldMappings (Resources/LiberaGpuParticle.compute): the scene depth, which only the engine has, then the
    // Owner Discontinuity (#128), the Emitter Delta (#182) and how the births are spread (#437), as Core's frame gives them for each step.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        const int FirstFrameRow = 4 /* of Scene Depth */, FrameRowCount = 6 + 5 + 8 + 5; // GpuParticle.lsl
        internal const int FieldMappingRowCount = FirstFrameRow + FrameRowCount;
        // W7c: a kernel reads the captured linear depth, through the effect -> view rows.
        bool readsSceneDepth;
        Texture sceneDepth; // null: not read, or there is none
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
            if (!readsSceneDepth && !fieldMappingsDirty || mappingBuffer == null) return;
            if (readsSceneDepth)
            {
                LiberaFxSceneDepth.Want(LiberaFxRenderViewFilter.EffectCamera(LiberaFxRenderViewFilter.Game, transform, NativeDescriptions.ViewDependentPerCamera));
                sceneDepth = LiberaFxSceneDepth.Mapping(effectToWorld * drawRows, fieldMappings) ? LiberaFxSceneDepth.Texture : null;
            }
            fieldMappingsDirty = false;
            mappingBuffer.SetData(fieldMappings);
        }
    }
}
