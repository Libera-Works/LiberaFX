#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/LiberaClipSubsystem.h"
#include "LiberaTestWorld.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Transport/LiberaSharedEffectWorld.h"
#include "Transport/LiberaSlotCopies.h"

// #370: what an effect on an animation costs in each frame while it lives. The game thread does not wait for the frame that
// another thread calculates, and the effect's slots are copied only when they have changed.
// Fixture: finish-cpu-rockets.lfxp (`LiberaFx.Tests --finish-fixtures <dir>`).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipFrameTest, "Libera.Runtime.ClipFrame",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaClipFrameTest::RunTest(const FString&)
{
    FString directory;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaFinishFixtures="), directory);
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read finish-cpu-rockets.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("finish-cpu-rockets.lfxp"))))) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();
    const auto step = [&](int32 count)
    {
        for (auto index = 0; index < count; ++index)
        {
            ++GFrameCounter;
            world->Tick(LEVELTICK_All, 1.0f / 60);
            world->SendAllEndOfFrameUpdates();
        }
    };

    auto* actor = world->SpawnActor<AActor>();
    auto* mesh = NewObject<USkeletalMeshComponent>(actor);
    actor->SetRootComponent(mesh);
    mesh->RegisterComponent();
    auto* clips = ULiberaClipSubsystem::Of(mesh);
    auto* effect = clips ? clips->Spawn(mesh, nullptr, package, FLiberaClipPlace()) : nullptr;
    if (TestNotNull(TEXT("The effect of an animation"), effect) &&
        TestTrue(TEXT("It plays: ") + effect->LastError, effect->GetState() == ELiberaEffectState::Playing))
    {
        step(10); // the advance starts early only after a few frames
        const auto before = LiberaSharedEffects::AdvanceCounts();
        step(20);
        const auto after = LiberaSharedEffects::AdvanceCounts();
        AddInfo(FString::Printf(TEXT("20 frames: %llu advances on another thread, %llu waits for one"), after.Started - before.Started, after.Joined - before.Joined));
        TestTrue(TEXT("The effect is calculated on another thread"), after.Started - before.Started >= 20);
        TestEqual(TEXT("The game thread does not wait for it"), after.Joined, before.Joined);
        TestTrue(TEXT("The effect still lives"), clips->NumSpawned() == 1 && !effect->IsOver());

        effect->SplineSlots.AddDefaulted();
        effect->BoneSlots.AddDefaulted();
        const auto start = LiberaSlotCopies::Count();
        step(20);
        TestEqual(TEXT("New slots are copied once each, not in every frame"), LiberaSlotCopies::Count() - start, uint64(2));
        effect->BoneSlots[0].Slot = effect->BoneSlots[0].Slot.ToLower();
        step(3);
        TestEqual(TEXT("A name that changes only its case is copied"), LiberaSlotCopies::Count() - start, uint64(3));
        effect->SplineSlots.Reset();
        step(3);
        TestEqual(TEXT("A list that becomes empty is copied"), LiberaSlotCopies::Count() - start, uint64(4));

        effect->Stop();
        TestTrue(TEXT("A stopped effect is over"), effect->IsOver());
        step(1);
        TestEqual(TEXT("and it is removed"), clips->NumSpawned(), 0);
    }
    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
    return !HasAnyErrors();
}
#endif
