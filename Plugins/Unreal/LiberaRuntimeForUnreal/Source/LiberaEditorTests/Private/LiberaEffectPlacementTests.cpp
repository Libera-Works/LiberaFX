#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaEffectActor.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaEffectActorFactory.h"
#include "Components/LiberaFieldComponents.h"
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
    auto unsupported = NewObject<UTexture2D>();
    auto error = FText{};
    auto factory = Cast<ULiberaEffectActorFactory>(FActorFactoryAssetProxy::GetFactoryForAssetObject(package));
    if (!TestNotNull(TEXT("Viewport discovers the effect package factory automatically"), factory)) return false;
    TestTrue(TEXT("Factory accepts an effect package"), factory->CanCreateActorFrom(FAssetData(package), error));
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
    if (auto actor = Cast<ALiberaEffectActor>(factory->CreateActor(package, world->PersistentLevel, transform));
        TestNotNull(TEXT("Dropping an effect creates its actor"), actor))
    {
        TestTrue(TEXT("Drop location is retained"), actor->GetActorLocation().Equals(transform.GetLocation()));
        TestTrue(TEXT("Drop rotation is retained"), actor->GetActorQuat().Equals(transform.GetRotation()));
        auto components = TArray<ULiberaEffectComponent*>{};
        actor->GetComponents(components);
        TestEqual(TEXT("Exactly one public effect component"), components.Num(), 1);
        TestEqual(TEXT("Dropped asset can be recovered from the actor"), factory->GetAssetFromActorInstance(actor), static_cast<UObject*>(package));
        TestTrue(TEXT("Matching asset slot is assigned without playback"),
            actor->EffectComponent->Package == package && !actor->EffectComponent->IsPlaying());
        // A Field Source of another actor ignores the effect, which never played. The list is set by text, as the Details panel does.
        auto* source = NewObject<ULiberaFieldSourceComponent>(world->SpawnActor<AActor>());
        const auto* list = FindFProperty<FProperty>(source->GetClass(), GET_MEMBER_NAME_CHECKED(ULiberaFieldSourceComponent, IgnoredEffects));
        TestTrue(TEXT("The picker of Ignored Effects offers the effects of the level"), list && list->HasMetaData(TEXT("UseComponentPicker")) &&
            list->HasMetaData(TEXT("AllowAnyActor")) && FindObject<UClass>(nullptr, *list->GetMetaData(TEXT("AllowedClasses"))) == ULiberaEffectComponent::StaticClass());
        TestTrue(TEXT("An effect in the level can be chosen in Ignored Effects before it plays"), list &&
            list->ImportText_InContainer(*FString::Printf(TEXT("((OtherActor=\"%s\",PathToComponent=\"%s\"))"), *actor->GetPathName(),
                *actor->EffectComponent->GetPathName(actor)), source, source, PPF_None) &&
            source->IgnoredEffects.Num() == 1 && source->IgnoredEffects[0].GetComponent(source->GetOwner()) == actor->EffectComponent);
        source->SetEffectIgnored(actor->EffectComponent, true);
        TestEqual(TEXT("An effect is ignored once"), source->IgnoredEffects.Num(), 1);
        source->SetEffectIgnored(actor->EffectComponent, false);
        TestTrue(TEXT("It can be taken out again"), source->IgnoredEffects.IsEmpty());
        actor->Destroy();
    }
    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
    return true;
}

#endif
