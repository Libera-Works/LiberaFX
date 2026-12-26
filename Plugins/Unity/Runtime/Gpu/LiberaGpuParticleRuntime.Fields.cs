using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // The rows of _FieldMappings, refreshed before a dispatch: the effect -> view rows of the Scene Depth slots, then the values of
    // the owner and of the emitter.
    public sealed partial class LiberaGpuParticleRuntime
    {
        // Scene Depth slots (W7c): the captured linear depth and effect -> view rows.
        int[] sceneDepthSlots;
        Vector4[] fieldMappings;

        void UploadFieldMappings()
        {
            if (sceneDepthSlots == null && !effectValuesDirty || mappingStandIn == null) return;
            fieldMappings ??= NewFieldMappings();
            // #128: the Owner Discontinuity rows after the field rows (LiberaGpuParticleRuntime.Discontinuity.cs).
            Array.Copy(effectValueRows, 0, fieldMappings, DiscontinuityRow, EffectValueRowCount);
            Array.Copy(emitterDeltaRows, 0, fieldMappings, EmitterDeltaRow, EmitterDeltaRowCount); // #182
            Array.Copy(birthRows, 0, fieldMappings, BirthRow, BirthRowCount); // #437
            effectValuesDirty = false;
            var consumerToWorld = effectToWorld * drawRows;
            if (sceneDepthSlots != null)
                LiberaFxSceneDepth.Want(LiberaFxRenderViewFilter.EffectCamera(LiberaFxRenderViewFilter.Game, transform, NativeDescriptions.ViewDependentPerCamera));
            if (sceneDepthSlots != null)
                foreach (var slot in sceneDepthSlots)
                {
                    if (slot * 4 + 3 >= DiscontinuityRow) continue;
                    var valid = LiberaFxSceneDepth.Mapping(consumerToWorld, out var r0, out var r1, out var r2, out var r3);
                    fieldMappings[slot * 4] = r0;
                    fieldMappings[slot * 4 + 1] = r1;
                    fieldMappings[slot * 4 + 2] = r2;
                    fieldMappings[slot * 4 + 3] = r3;
                    simulate.SetTexture(simulateKernel, FlowMapIds[slot], valid ? LiberaFxSceneDepth.Texture : (Texture)Texture2D.blackTexture);
                }
            mappingStandIn.SetData(fieldMappings);
        }
    }
}
