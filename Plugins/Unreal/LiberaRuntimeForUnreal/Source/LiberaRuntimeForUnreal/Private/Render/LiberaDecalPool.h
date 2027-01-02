// #171 the engine decals one CPU Decal Renderer card draws (docs/site/decal-renderer.md): UDecalComponents owned by
// the effect's actor, grown as particles appear, hidden when fewer are alive, destroyed with the card. #518: in the editor they
// also stay hidden until the shaders of LIBERA's own decal material are there; the engine would draw them with its default one.
#pragma once
#include "Components/DecalComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "UObject/WeakObjectPtr.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "LiberaEditorServices.h"

class FLiberaDecalPool final
{
public:
    // sortOrder: of the card, Core's (#647); the decal with the higher one covers the other.
    FLiberaDecalPool(AActor& owner, int32 sortOrder) : SortOrder(sortOrder), Owner(&owner) {}
    FLiberaDecalPool(const FLiberaDecalPool&) = delete;
    FLiberaDecalPool& operator=(const FLiberaDecalPool&) = delete;
    ~FLiberaDecalPool()
    {
        if (Waiting.IsValid()) FTSTicker::RemoveTicker(Waiting);
        for (const auto& decal : Decals)
            if (decal.IsValid()) decal->DestroyComponent();
    }

    // The first count decals, made visible and given material; the rest hidden. Null when the actor is gone.
    UDecalComponent* At(int32 index, UMaterialInterface* material)
    {
        auto* actor = Owner.Get();
        if (!actor) return nullptr;
        Material = material;
        while (Decals.Num() <= index)
        {
            auto* decal = NewObject<UDecalComponent>(actor, NAME_None, RF_Transient);
            if (!decal) return nullptr;
            decal->SortOrder = SortOrder;
            decal->FadeScreenSize = 0; // #647: a small one is drawn too, as in every engine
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
        Shown = visible ? count : 0;
        if (Shown > 0 && IsHeldBack())
        {
            Apply(0);
            // Its own ticker: nothing calls Show again for an effect that is paused.
            if (!Waiting.IsValid())
                Waiting = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
                {
                    if (IsHeldBack()) return true;
                    Waiting.Reset();
                    Apply(Shown);
                    if (auto* editor = ILiberaEditorServices::Get()) editor->RedrawViewports(); // one that is not in real time
                    return false;
                }));
            return;
        }
        Apply(Shown);
    }

    int32 Num() const { return Decals.Num(); }

private:
    void Apply(int32 count)
    {
        for (auto index = 0; index < Decals.Num(); ++index)
            if (auto* decal = Decals[index].Get()) decal->SetVisibility(index < count);
    }

    bool IsHeldBack() const
    {
        auto* editor = ILiberaEditorServices::Get();
        const auto* actor = editor ? Owner.Get() : nullptr;
        const auto* world = actor ? actor->GetWorld() : nullptr;
        return world && editor->IsHeldBack(Material.Get(), world->GetFeatureLevel());
    }

    FTSTicker::FDelegateHandle Waiting;
    TWeakObjectPtr<UMaterialInterface> Material; // the card's, as At was given it last
    const int32 SortOrder;
    int32 Shown = 0; // what Show wants to be seen
    TWeakObjectPtr<AActor> Owner;
    TArray<TWeakObjectPtr<UDecalComponent>> Decals;
};
