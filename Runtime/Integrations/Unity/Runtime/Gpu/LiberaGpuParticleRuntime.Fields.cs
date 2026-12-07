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
        Vector4[] fieldMappings;

        void UploadFieldMappings()
        {
            if (fieldSources == null || mappingStandIn == null) return;
            fieldMappings ??= new Vector4[mappingStandIn.count];
            var consumerToWorld = effectToWorld * drawRows;
            for (var slot = 0; slot < fieldSources.Length && slot * 4 + 3 < fieldMappings.Length; ++slot)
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
