// #300 (docs/design/shared-materials.md, section 4): named material parameters as per-instance custom data: how many floats an
// instance needs, and the values of the instances the CPU writes (the GPU chain: LiberaGpuInstanceParameters.cpp).
#pragma once

#include "CoreMinimal.h"
#include "liberafx/LbDrawDescription.h"

namespace LiberaInstanceParameters
{
// The custom data floats after the colour (channels 0-3): today's count, or up to the last parameter channel.
inline int32 ExtraFloats(const liberafx::draw::MaterialParameters& parameters, int32 today)
{
    return FMath::Max(today, int32(parameters.endChannel()) - 4);
}

// Widens instance data of stride floats each (after the colour) to ExtraFloats: the unused channels are 0, the parameters
// come from each instance's output row, outputs + order[i % count] * rowStride (count particles per part, the parts after
// one another). Without parameters nothing changes. Returns the new stride.
inline int32 Append(const liberafx::draw::MaterialParameters& parameters, const TArray<double>& outputs, int32 rowStride,
    const TArray<uint32>& order, int32 count, int32 instances, int32 stride, TArray<float>& extra)
{
    const auto wide = ExtraFloats(parameters, stride);
    if (parameters.empty()) return stride;
    auto values = TArray<float>{};
    values.SetNumZeroed(instances * wide);
    for (auto index = 0; index < instances; ++index)
    {
        auto* row = values.GetData() + index * wide;
        if (stride > 0) FMemory::Memcpy(row, extra.GetData() + index * stride, stride * sizeof(float));
        parameters.write(outputs.GetData() + SIZE_T(order[index % count]) * rowStride, row + parameters.firstChannel - 4);
    }
    extra = MoveTemp(values);
    return wide;
}
}
