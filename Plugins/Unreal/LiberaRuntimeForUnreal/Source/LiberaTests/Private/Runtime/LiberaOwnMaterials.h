#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace LiberaOwnMaterials
{
// #300: the live material instances an effect made for itself (shared ones are in the transient package).
inline int32 Count(const UObject& effect)
{
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    auto count = 0;
    ForEachObjectWithOuter(&effect, [&count](UObject* object) { count += object->IsA<UMaterialInstanceDynamic>() ? 1 : 0; });
    return count;
}
}
#endif
