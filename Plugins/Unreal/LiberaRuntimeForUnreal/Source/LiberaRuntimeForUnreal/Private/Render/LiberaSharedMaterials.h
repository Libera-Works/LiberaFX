#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialParameters.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UTexture;

// #300 (docs/design/shared-materials.md): one material instance per (source material, constant values), shared by every
// effect that draws with it. A shared instance is never changed after Share: its values are all given before, and a draw that
// sets a parameter later has its own, by Make or Own. Game thread. Only the draws keep the instance and so its textures alive;
// the garbage collector takes it after the last one.
namespace LiberaSharedMaterials
{
// What a material is made of. To look for an equal one makes no object.
struct FValues
{
    UMaterialInterface* Parent = nullptr;
    TArray<TPair<FMaterialParameterInfo, float>, TInlineAllocator<8>> Scalars;
    TArray<TPair<FMaterialParameterInfo, FLinearColor>, TInlineAllocator<4>> Vectors;
    TArray<TPair<FMaterialParameterInfo, UTexture*>, TInlineAllocator<4>> Textures;

    // As the engine's setters: a value that is set again replaces the one before.
    void Scalar(const FMaterialParameterInfo& parameter, float value) { Set(Scalars, parameter, value); }
    void Vector(const FMaterialParameterInfo& parameter, const FLinearColor& value) { Set(Vectors, parameter, value); }
    void Texture(const FMaterialParameterInfo& parameter, UTexture* value) { Set(Textures, parameter, value); }

private:
    template <typename TList, typename TValue>
    static void Set(TList& list, const FMaterialParameterInfo& parameter, const TValue& value)
    {
        if (auto* known = list.FindByPredicate([&](const auto& item) { return item.Key == parameter; })) known->Value = value;
        else list.Emplace(parameter, value);
    }
};

// The live instance with these values, or a new one that later calls find (its outer is the transient package, as that of every
// material an effect makes: an object keeps its outer, and the effect keeps the material).
LIBERARUNTIMEFORUNREAL_API UMaterialInstanceDynamic* Share(const FValues& values);

// A new instance with these values for one draw alone.
LIBERARUNTIMEFORUNREAL_API UMaterialInstanceDynamic* Make(const FValues& values);

// A copy of material for one draw alone.
LIBERARUNTIMEFORUNREAL_API UMaterialInstanceDynamic* Own(const UMaterialInstanceDynamic* material);

// The shared instances alive.
LIBERARUNTIMEFORUNREAL_API const TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Live();

#if WITH_DEV_AUTOMATION_TESTS
// The shared instances alive that no longer have the values they were made with: each is a fault.
LIBERARUNTIMEFORUNREAL_API TArray<UMaterialInstanceDynamic*> Changed();
#endif
}
