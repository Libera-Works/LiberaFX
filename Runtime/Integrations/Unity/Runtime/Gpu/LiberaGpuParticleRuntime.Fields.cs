using UnityEngine;

namespace LiberaFx.Unity
{
    // Field2D slots (#82, Sample Field / Field Inside), as Unreal: each slot samples its producer's
    // FieldOutput on the producer plane. Before every dispatch the slot's mapping rows are refreshed:
    // rows 0-1 map simulation space to the producer uv, rows 2-3 hold the producer's grid axes in
    // simulation space with the grid width / height in w (nearest sampling).
    public sealed partial class LiberaGpuParticleRuntime
    {
        ILiberaGpuFieldSource[] fieldSources;
        // Scene Depth slots (W7c): the captured linear depth and effect -> view rows.
        int[] sceneDepthSlots;
        Vector4[] fieldMappings;

        void UploadFieldMappings()
        {
            if (fieldSources == null && sceneDepthSlots == null || mappingStandIn == null) return;
            fieldMappings ??= new Vector4[mappingStandIn.count];
            var consumerToWorld = effectToWorld * drawRows;
            // Without a depth source, capture the main camera (built-in render pipeline).
            if (sceneDepthSlots != null && !LiberaFxSceneDepth.HasSource && Camera.main) LiberaFxSceneDepth.Capture(Camera.main);
            if (sceneDepthSlots != null)
                foreach (var slot in sceneDepthSlots)
                {
                    if (slot * 4 + 3 >= fieldMappings.Length) continue;
                    var valid = LiberaFxSceneDepth.Mapping(consumerToWorld, out var r0, out var r1, out var r2, out var r3);
                    fieldMappings[slot * 4] = r0;
                    fieldMappings[slot * 4 + 1] = r1;
                    fieldMappings[slot * 4 + 2] = r2;
                    fieldMappings[slot * 4 + 3] = r3;
                    simulate.SetTexture(simulateKernel, FlowMapIds[slot], valid ? LiberaFxSceneDepth.Texture : (Texture)Texture2D.blackTexture);
                }
            for (var slot = 0; fieldSources != null && slot < fieldSources.Length && slot * 4 + 3 < fieldMappings.Length; ++slot)
            {
                var source = fieldSources[slot];
                if (source == null) continue;
                source.GetMapping(consumerToWorld, out var uvU, out var uvV, out var axisU, out var axisV);
                source.GetGridSize(out var width, out var height);
                axisU.w = width;
                axisV.w = height;
                fieldMappings[slot * 4] = uvU;
                fieldMappings[slot * 4 + 1] = uvV;
                fieldMappings[slot * 4 + 2] = axisU;
                fieldMappings[slot * 4 + 3] = axisV;
            }
            mappingStandIn.SetData(fieldMappings);
        }
    }
}
