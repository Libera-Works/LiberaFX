// #171 the engine decals one CPU Decal Renderer card draws (docs/site/decal-renderer.md): UDecalComponents owned by
// the effect's actor, grown as particles appear, hidden when fewer are alive, destroyed with the card.
#pragma once
#include "Components/DecalComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "UObject/WeakObjectPtr.h"

class FLiberaDecalPool final
{
public:
    explicit FLiberaDecalPool(AActor& owner) : Owner(&owner) {}
    FLiberaDecalPool(const FLiberaDecalPool&) = delete;
    FLiberaDecalPool& operator=(const FLiberaDecalPool&) = delete;
    ~FLiberaDecalPool()
    {
        for (const auto& decal : Decals)
            if (decal.IsValid()) decal->DestroyComponent();
    }

    // The first count decals, made visible and given material; the rest hidden. Null when the actor is gone.
    UDecalComponent* At(int32 index, UMaterialInterface* material)
    {
        auto* actor = Owner.Get();
        if (!actor) return nullptr;
        while (Decals.Num() <= index)
        {
            auto* decal = NewObject<UDecalComponent>(actor, NAME_None, RF_Transient);
            if (!decal) return nullptr;
            decal->SetupAttachment(actor->GetRootComponent());
            decal->RegisterComponent();
            decal->SetDecalMaterial(material);
            Decals.Emplace(decal);
        }
        auto* decal = Decals[index].Get();
        if (decal && decal->GetDecalMaterial() != material) decal->SetDecalMaterial(material);
        return decal;
    }

    void Show(int32 count, bool visible)
    {
        for (auto index = 0; index < Decals.Num(); ++index)
            if (auto* decal = Decals[index].Get()) decal->SetVisibility(visible && index < count);
    }

    int32 Num() const { return Decals.Num(); }

private:
    TWeakObjectPtr<AActor> Owner;
    TArray<TWeakObjectPtr<UDecalComponent>> Decals;
};
