#if WITH_DEV_AUTOMATION_TESTS

// The renderer of docs/site/project-renderers.md, which shows this code: Tools/Test-DocumentationLinks.py compares them.
#include "Render/LiberaRenderers.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

class FRings final : public ILiberaRenderer
{
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Items;

public:
    void Begin(const FLiberaRendererSetup& Setup) override
    {
        auto* Parent = Setup.Parent.Get();
        auto* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        for (auto Index = 0; Index < 64; ++Index)
        {
            auto* Item = NewObject<UStaticMeshComponent>(Parent->GetOwner(), NAME_None, RF_Transient);
            Item->SetStaticMesh(Mesh);
            if (Setup.Material.IsValid()) Item->SetMaterial(0, Setup.Material.Get());
            Item->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Item->SetupAttachment(Parent);
            Item->RegisterComponent();
            Items.Add(Item);
        }
    }

    void Draw(const FLiberaRendererFrame& Frame) override
    {
        const auto Places = Frame.Column<FVector3f>(TEXT("position"));
        for (auto Index = 0; Index < Items.Num(); ++Index)
        {
            auto* Item = Items[Index].Get();
            if (!Item) continue;
            Item->SetVisibility(Index < Places.Num());
            if (Index < Places.Num()) Item->SetRelativeLocation(FVector(Places[Index]));
        }
    }
};

void RegisterRings()
{
    FLiberaRenderers::Register(TEXT("studio.renderers.fx/Rings"), TEXT("7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11"),
        [] { return MakeUnique<FRings>(); });
}

// For LiberaProjectRendererTests.cpp.
TUniquePtr<ILiberaRenderer> MakeSampleRings() { return MakeUnique<FRings>(); }

#endif
