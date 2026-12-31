#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaEffectActor.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaEffectActorFactory.h"
#include "LiberaGpuEffectAsset.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaGpuEffectRuntime.h"
#include "AssetRegistry/AssetData.h"
#include "AssetSelection.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEffectPlacementTest,
    "Libera.Editor.Effect.ViewportAssetPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEffectPlacementTest::RunTest(const FString&)
{
    if (!TestNotNull(TEXT("Editor placement service"), GEditor)) return false;
    auto package = NewObject<ULiberaSpawnableAsset>(GetTransientPackage(), NAME_None, RF_Transient);
    auto gpuEffect = NewObject<ULiberaGpuEffectAsset>(GetTransientPackage(), NAME_None, RF_Transient);
    auto unsupported = NewObject<UTexture2D>();
    auto error = FText{};
    auto factory = Cast<ULiberaEffectActorFactory>(FActorFactoryAssetProxy::GetFactoryForAssetObject(package));
    if (!TestNotNull(TEXT("Viewport discovers the effect package factory automatically"), factory)) return false;
    TestTrue(TEXT("Factory accepts standalone GPU effects"), factory->CanCreateActorFrom(FAssetData(gpuEffect), error));
    TestFalse(TEXT("Factory rejects unrelated assets"), factory->CanCreateActorFrom(FAssetData(unsupported), error));
    TestTrue(TEXT("Invalid asset rejection is explained"), !error.IsEmpty());
    TestTrue(TEXT("Only the public effect component is addable"),
        ULiberaEffectComponent::StaticClass()->HasMetaData(TEXT("BlueprintSpawnableComponent")) &&
        !ULiberaSpawnableComponent::StaticClass()->HasMetaData(TEXT("BlueprintSpawnableComponent")) &&
        !ULiberaGpuEffectRuntime::StaticClass()->IsChildOf(UActorComponent::StaticClass()));
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Editor, false, FName(TEXT("LiberaEffectPlacementWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated placement world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(world);
    auto transform = FTransform(FRotator(0, 35, 0), FVector(120, -40, 75));
    for (auto asset : {static_cast<UObject*>(package), static_cast<UObject*>(gpuEffect)})
    {
        auto actor = Cast<ALiberaEffectActor>(factory->CreateActor(asset, world->PersistentLevel, transform));
        if (!TestNotNull(TEXT("Dropping an effect creates its actor"), actor)) continue;
        TestTrue(TEXT("Drop location is retained"), actor->GetActorLocation().Equals(transform.GetLocation()));
        TestTrue(TEXT("Drop rotation is retained"), actor->GetActorQuat().Equals(transform.GetRotation()));
        auto components = TArray<ULiberaEffectComponent*>{};
        actor->GetComponents(components);
        TestEqual(TEXT("Exactly one public effect component"), components.Num(), 1);
        TestEqual(TEXT("Dropped asset can be recovered from the actor"), factory->GetAssetFromActorInstance(actor), asset);
        TestTrue(TEXT("Matching asset slot is assigned without playback"),
            actor->EffectComponent->Package == Cast<ULiberaSpawnableAsset>(asset) &&
            actor->EffectComponent->GpuEffect == Cast<ULiberaGpuEffectAsset>(asset) &&
            !actor->EffectComponent->IsPlaying());
        actor->Destroy();
    }
    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
    return true;
}

#endif
