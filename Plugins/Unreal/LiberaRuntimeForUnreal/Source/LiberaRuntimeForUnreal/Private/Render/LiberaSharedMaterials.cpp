#include "LiberaSharedMaterials.h"

#include "Engine/Texture.h"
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

#if WITH_DEV_AUTOMATION_TESTS
static TMap<TWeakObjectPtr<UMaterialInstanceDynamic>, FValues>& MadeWith()
{
    static TMap<TWeakObjectPtr<UMaterialInstanceDynamic>, FValues> made;
    return made;
}
#endif

// The makers give their parameters in one fixed order, so equal sets are equal arrays.
template <typename TParameter, typename TList>
static bool Same(const TArray<TParameter>& left, const TList& right)
{
    if (left.Num() != right.Num()) return false;
    for (auto index = 0; index < left.Num(); ++index)
        if (!(left[index].ParameterInfo == right[index].Key) || !(left[index].ParameterValue == right[index].Value)) return false;
    return true;
}

static bool Has(const UMaterialInstanceDynamic& material, const FValues& values)
{
    return material.Parent == values.Parent && material.DoubleVectorParameterValues.IsEmpty() && Same(material.ScalarParameterValues, values.Scalars) &&
        Same(material.VectorParameterValues, values.Vectors) && Same(material.TextureParameterValues, values.Textures);
}

UMaterialInstanceDynamic* Share(const FValues& values)
{
    check(IsInGameThread());
    auto& shared = Shared();
    for (auto index = shared.Num() - 1; index >= 0; --index)
    {
        auto* candidate = shared[index].Get();
        if (!candidate) shared.RemoveAtSwap(index);
        else if (Has(*candidate, values)) return candidate;
    }
    auto* made = Make(values);
    if (!made) return nullptr;
    shared.Emplace(made);
#if WITH_DEV_AUTOMATION_TESTS
    for (auto item = MadeWith().CreateIterator(); item; ++item)
        if (!item->Key.IsValid()) item.RemoveCurrent();
    MadeWith().Add(made, values);
#endif
    return made;
}

UMaterialInstanceDynamic* Make(const FValues& values)
{
    auto* made = values.Parent ? UMaterialInstanceDynamic::Create(values.Parent, GetTransientPackage()) : nullptr;
    if (!made) return nullptr;
    for (const auto& item : values.Scalars) made->SetScalarParameterValueByInfo(item.Key, item.Value);
    for (const auto& item : values.Vectors) made->SetVectorParameterValueByInfo(item.Key, item.Value);
    for (const auto& item : values.Textures) made->SetTextureParameterValueByInfo(item.Key, item.Value);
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

#if WITH_DEV_AUTOMATION_TESTS
TArray<UMaterialInstanceDynamic*> Changed()
{
    auto changed = TArray<UMaterialInstanceDynamic*>{};
    for (const auto& item : MadeWith())
        if (auto* material = item.Key.Get(); material && !Has(*material, item.Value)) changed.Add(material);
    return changed;
}
#endif
}
