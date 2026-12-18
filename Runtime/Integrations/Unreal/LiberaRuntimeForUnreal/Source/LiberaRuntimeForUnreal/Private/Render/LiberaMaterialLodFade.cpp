#include "LiberaMaterialLodFade.h"

#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "SceneTypes.h"
#include "UObject/ObjectKey.h"

namespace LiberaMaterialLodFade
{
static_assert(kLbFirstLane + kLbLanes == FCustomPrimitiveData::NumCustomPrimitiveDataFloats);

bool Reads(const UMaterialInterface* material)
{
    check(IsInGameThread());
    const auto* base = material ? material->GetMaterial() : nullptr;
    if (!base) return false;
    struct FKnown { FGuid State; bool bReads = false; };
    static TMap<TObjectKey<UMaterialInterface>, FKnown> known;
    if (const auto* found = known.Find(material); found && found->State == base->StateId) return found->bReads;
    auto reads = false;
    const auto scan = [&](EMaterialParameterType type, int32 lanes)
    {
        auto parameters = TMap<FMaterialParameterInfo, FMaterialParameterMetadata>{};
        material->GetAllParametersOfType(type, parameters);
        for (const auto& parameter : parameters)
        {
            const auto first = parameter.Value.PrimitiveDataIndex;
            reads |= first != INDEX_NONE && first + lanes > kLbFirstLane;
        }
    };
    scan(EMaterialParameterType::Scalar, 1);
    scan(EMaterialParameterType::Vector, 4);
    known.Add(material, {base->StateId, reads});
    return reads;
}

FVector3f Stored(const double fade[4])
{
    return {static_cast<float>(1.0 - fade[0]), static_cast<float>(1.0 - fade[1]), static_cast<float>(fade[2])};
}
}
