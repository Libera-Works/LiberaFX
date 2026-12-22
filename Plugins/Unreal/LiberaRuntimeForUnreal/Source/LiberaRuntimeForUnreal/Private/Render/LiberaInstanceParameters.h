// #300 (docs/design/shared-materials.md, section 4): named material parameters as per-instance custom data: how many floats an
// instance needs, and the values of the instances the CPU writes (the GPU chain: LiberaGpuInstanceParameters.cpp).
#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "../../../../Shaders/Public/LiberaParams/Parameters.ush" // only #defines: LIBERA FX's own channels and defaults

namespace LiberaInstanceParameters
{
// The custom data floats after the colour (channels 0-3): today's count, or up to the last parameter channel.
inline int32 ExtraFloats(const liberafx::draw::MaterialParameters& parameters, int32 today)
{
    return FMath::Max(today, int32(parameters.endChannel()) - 4);
}

// #375: whether the material may move the vertices by World Offset (FLiberaNativeInstancedMeshPrimitive::bVertexOffset).
inline bool MovesVertices(const liberafx::draw::MaterialParameters& parameters)
{
    return parameters.port(liberafx::draw::kLbWorldOffsetChannel) >= 0;
}

// ParticleValuesEnabled of a Procedural Model's material (#337): 0 = its instances end at the colour, so every other value is
// zero; 3 = channels 4-15 hold its particles' custom lanes (Editor/Models/Graph/ModelParticleValues.cs); 2 = they hold none.
inline float ModelValues(const liberafx::draw::MaterialParameters& parameters)
{
    return parameters.empty() ? 0.0f : parameters.firstChannel < 16 ? 3.0f : 2.0f;
}

// What an instance holds in a custom data vector before its parameters that nothing fills: LIBERA FX's own default, as a
// material gets when the instance ends before it. The same on the GPU: LiberaUnusedVector in LiberaGpuModelSceneWriter.usf.
inline FVector4f UnusedVector(int32 vector)
{
    const auto float4 = [](double x, double y, double z, double w) { return FVector4f(float(x), float(y), float(z), float(w)); };
    switch (vector * 4)
    {
    case LIBERA_CHANNEL_libera_FlipbookCurrent: return LIBERA_DEFAULT_libera_FlipbookCurrent;
    case LIBERA_CHANNEL_libera_FlipbookNext: return LIBERA_DEFAULT_libera_FlipbookNext;
    case LIBERA_CHANNEL_libera_FlipbookTime: return LIBERA_DEFAULT_libera_FlipbookTime;
    case LIBERA_CHANNEL_libera_ParticleTime: return LIBERA_DEFAULT_libera_ParticleTime;
    default: return float4(0, 0, 0, 0);
    }
}

// Widens instance data of stride floats each (after the colour) to ExtraFloats: the unused vectors are UnusedVector, the parameters
// come from each instance's output row, outputs + order[i % count] * rowStride (count particles per part, the parts after
// one another), the world ports (#375) in basis. Without parameters nothing changes. Returns the new stride.
inline int32 Append(const liberafx::draw::MaterialParameters& parameters, const TArray<double>& outputs, int32 rowStride,
    const TArray<uint32>& order, int32 count, int32 instances, int32 stride, const liberafx::CoordinateBasis& basis,
    TArray<float>& extra)
{
    const auto wide = ExtraFloats(parameters, stride);
    if (parameters.empty()) return stride;
    const auto host = liberafx::EffectToHost{basis};
    auto values = TArray<float>{};
    values.SetNumZeroed(instances * wide);
    for (auto index = 0; index < instances; ++index)
    {
        auto* row = values.GetData() + index * wide;
        if (stride > 0) FMemory::Memcpy(row, extra.GetData() + index * stride, stride * sizeof(float));
        for (auto vector = FMath::DivideAndRoundUp(stride, 4) + 1; vector < int32(parameters.firstChannel) / 4; ++vector)
        {
            const auto unused = UnusedVector(vector);
            FMemory::Memcpy(row + vector * 4 - 4, &unused, sizeof(unused));
        }
        parameters.write(outputs.GetData() + SIZE_T(order[index % count]) * rowStride, row + parameters.firstChannel - 4, host);
    }
    extra = MoveTemp(values);
    return wide;
}
}
