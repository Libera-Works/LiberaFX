#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Materials/MaterialInstanceDynamic.h"
#include "Render/LiberaSharedMaterials.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"

namespace LiberaOwnMaterials
{
// The material instances in the transient package that are not shared.
inline TSet<FObjectKey> Living()
{
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    auto living = TSet<FObjectKey>{};
    for (TObjectIterator<UMaterialInstanceDynamic> it; it; ++it)
        if (it->GetOuter() == GetTransientPackage() && !LiberaSharedMaterials::Live().Contains(*it)) living.Add(FObjectKey(*it));
    return living;
}

// #300: how many of them were made since and are still there, as those an effect makes for itself.
inline int32 Count(const TSet<FObjectKey>& before) { return Living().Difference(before).Num(); }
}
#endif
