#include "LiberaEngineLights.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaNativeRenderPrimitivesShared.h"
#include "LiberaSpawnableComponent.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SceneManagement.h"

struct FLiberaEngineLightList
{
    TArray<FSimpleLightEntry> Entries;
    TArray<FSimpleLightPerViewEntry> Places;
};

// The engine's own version asks a primitive component, and there is none.
struct FLiberaEngineLightsProxyDesc final : FPrimitiveSceneProxyDesc
{
    virtual void GetUsedMaterials(TArray<UMaterialInterface*>&, bool) const override {}
};

class FLiberaEngineLightsProxy final : public FPrimitiveSceneProxy
{
public:
    explicit FLiberaEngineLightsProxy(const FPrimitiveSceneProxyDesc& description) : FPrimitiveSceneProxy(description) {}

    virtual SIZE_T GetTypeHash() const override
    {
        static auto unique = 0;
        return reinterpret_cast<SIZE_T>(&unique);
    }

    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* view) const override
    {
        auto relevance = FPrimitiveViewRelevance{};
        relevance.bDrawRelevance = !Lights.Entries.IsEmpty() && IsShown(view);
        relevance.bDynamicRelevance = relevance.bDrawRelevance;
        relevance.bHasSimpleLights = relevance.bDrawRelevance;
        return relevance;
    }

    virtual void GatherSimpleLights(const FSceneViewFamily&, FSimpleLightArray& out) const override
    {
        for (auto index = 0; index < Lights.Entries.Num(); ++index)
        {
            // Every view has the same place; other primitives may have given places of their own to each view.
            if (!out.InstancePerViewDataIndices.IsEmpty())
            {
                auto& at = out.InstancePerViewDataIndices.AddZeroed_GetRef();
                at.PerViewIndex = out.PerViewData.Num();
            }
            out.InstanceData.Add(Lights.Entries[index]);
            out.PerViewData.Add(Lights.Places[index]);
        }
    }

    virtual uint32 GetMemoryFootprint() const override
    {
        return static_cast<uint32>(sizeof(*this) + GetAllocatedSize() + Lights.Entries.GetAllocatedSize() + Lights.Places.GetAllocatedSize());
    }

    FLiberaEngineLightList Lights; // render thread
};

FLiberaEngineLights::FLiberaEngineLights(ULiberaSpawnableComponent& owner)
    : Owner(&owner), Lists(MakeShared<TLiberaReturnedLists<FLiberaEngineLightList>, ESPMode::ThreadSafe>())
{
}

void FLiberaEngineLights::Remove()
{
    check(IsInGameThread());
    if (!Scene || bRemoved) return;
    bRemoved = true;
    Scene->RemovePrimitive(&SceneDesc);
    Scene->ReleasePrimitive(&SceneDesc);
    RemovalFence.BeginFence();
}

FLiberaEngineLights::~FLiberaEngineLights()
{
    Remove();
    if (bRemoved) RemovalFence.Wait(); // the scene reads SceneDesc until then
}

bool FLiberaEngineLights::Create(const FBox& bounds)
{
    auto* owner = Owner.Get();
    auto* actor = owner ? owner->GetOwner() : nullptr;
    auto* world = actor ? actor->GetWorld() : nullptr;
    if (!world || !world->Scene) return false;
    auto description = FLiberaEngineLightsProxyDesc{};
    description.Scene = world->Scene;
    description.World = world;
    description.Owner = actor;
    description.Component = owner;
    description.CustomPrimitiveData = &CustomPrimitiveData;
    description.FeatureLevel = world->Scene->GetFeatureLevel();
    description.Mobility = EComponentMobility::Movable;
    description.CastShadow = false;
    description.bCastDynamicShadow = false;
    description.bCastStaticShadow = false;
    description.bIsVisible = true;
    description.bRenderInMainPass = true;
    OwnerObject.Reset(owner);
    auto worldBounds = FBoxSphereBounds{};
    LiberaNativeRenderPrimitives::SetInitialSceneState(SceneDesc, SceneData, CustomPrimitiveData, *owner, *world->Scene, FTransform::Identity,
        FBoxSphereBounds(bounds), worldBounds, FLiberaDrawPlacement{});
    Proxy = new FLiberaEngineLightsProxy(description);
    SceneData.SceneProxy = Proxy;
    Scene = world->Scene;
    Scene->AddPrimitive(&SceneDesc);

    static auto warned = false;
    const auto platform = Scene->GetShaderPlatform();
    if (!warned && Scene->GetFeatureLevel() <= ERHIFeatureLevel::ES3_1 && !IsMobileDeferredShadingEnabled(platform) &&
        !MobileForwardEnableParticleLights(platform))
    {
        warned = true;
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: the engine lights of a Light Renderer light nothing in the mobile forward renderer: ")
            TEXT("set r.Mobile.Forward.EnableParticleLights=1 in the project's renderer settings, or use fake lights."));
    }
    return true;
}

void FLiberaEngineLights::Show(const std::vector<liberafx::draw::Light>& lights)
{
    check(IsInGameThread() && !bRemoved);
    if (lights.empty() && Count == 0) return;
    auto shown = Lists->Take();
    auto& entries = shown.Entries;
    auto& places = shown.Places;
    entries.Reset();
    places.Reset();
    auto bounds = FBox(ForceInit);
    for (const auto& light : lights)
    {
        const auto place = FVector(light.position[0], light.position[1], light.position[2]);
        auto& entry = entries.AddDefaulted_GetRef();
        entry.Color = FVector3f(light.tint[0], light.tint[1], light.tint[2]) * light.strength * UE_PI; // the renderer divides matte light by pi
        entry.Radius = light.radius;
        entry.Exponent = 0; // the inverse square, which ends at the radius
        entry.VolumetricScatteringIntensity = 0;
        entry.bAffectTranslucency = true;
        entry.LightId = FSimpleLightId(static_cast<int32>(light.slot), static_cast<int32>(PointerHash(this)));
        places.AddDefaulted_GetRef().Position = place;
        bounds += FBox::BuildAABB(place, FVector(light.radius));
    }
    if (!Scene && !Create(bounds)) return Lists->Return(MoveTemp(shown));
    Count = entries.Num();
    if (bounds.IsValid)
    {
        SceneDesc.Bounds = FBoxSphereBounds(bounds);
        SceneDesc.LocalBounds = SceneDesc.Bounds; // the primitive stands at the origin
        Scene->UpdatePrimitiveTransform(&SceneDesc);
    }
    ENQUEUE_RENDER_COMMAND(LiberaEngineLightsShow)([proxy = Proxy, shown = MoveTemp(shown), lists = Lists](FRHICommandListImmediate&) mutable
    {
        Swap(proxy->Lights, shown);
        lists->Return(MoveTemp(shown));
    });
}
