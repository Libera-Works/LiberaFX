#include "LiberaSharedMaterials.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtr.h"

namespace LiberaSharedMaterials
{
static TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Shared()
{
    static TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> shared;
    return shared;
}

// The makers set their parameters in one fixed order, so equal sets are equal arrays.
template <typename TValue>
static bool Same(const TArray<TValue>& left, const TArray<TValue>& right)
{
    if (left.Num() != right.Num()) return false;
    for (auto index = 0; index < left.Num(); ++index)
        if (!(left[index].ParameterInfo == right[index].ParameterInfo) || !(left[index].ParameterValue == right[index].ParameterValue))
            return false;
    return true;
}

UMaterialInstanceDynamic* Share(UMaterialInstanceDynamic* made)
{
    check(IsInGameThread());
    if (!made) return nullptr;
    auto& shared = Shared();
    for (auto index = shared.Num() - 1; index >= 0; --index)
    {
        auto* candidate = shared[index].Get();
        if (!candidate)
        {
            shared.RemoveAtSwap(index);
            continue;
        }
        if (candidate == made || (candidate->Parent == made->Parent && Same(candidate->ScalarParameterValues, made->ScalarParameterValues) &&
                Same(candidate->VectorParameterValues, made->VectorParameterValues) &&
                Same(candidate->DoubleVectorParameterValues, made->DoubleVectorParameterValues) &&
                Same(candidate->TextureParameterValues, made->TextureParameterValues)))
            return candidate;
    }
    shared.Emplace(made);
    return made;
}

UMaterialInstanceDynamic* Own(const UMaterialInstanceDynamic* material)
{
    auto* own = material ? UMaterialInstanceDynamic::Create(material->Parent, GetTransientPackage()) : nullptr;
    if (own) own->CopyParameterOverrides(const_cast<UMaterialInstanceDynamic*>(material));
    return own;
}

const TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Live()
{
    auto& shared = Shared();
    shared.RemoveAllSwap([](const auto& item) { return !item.IsValid(); });
    return shared;
}
}
