#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// #574: Spawn Libera Effect at Location, with attach.lfxp (one-particle systems pinned to points of their owner). One effect starts where a
// character's bone is and belongs to the character, one belongs to the level. Neither may follow the character; the first ends with it,
// the second with the level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnAtLocationTest, "Libera.Runtime.EngineContent.SpawnAtLocation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnAtLocationTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineContentFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineContentFixtures"));
    auto lines = TArray<FString>{};
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Read attach.txt"), FFileHelper::LoadFileToStringArray(lines, *(directory / TEXT("attach.txt")))) ||
        !TestTrue(TEXT("Read attach.lfxp"), FFileHelper::LoadFileToArray(bytes, *(directory / TEXT("attach.lfxp"))))) return false;
    auto pins = TArray<FVector>{}; // effect (x, y, z) metres is Unreal (z, x, y) x 100 cm
    for (const auto& line : lines)
    {
        auto words = TArray<FString>{};
        line.ParseIntoArrayWS(words);
        if (words.Num() == 4 && words[0] == TEXT("pin"))
            pins.Add(FVector(FCString::Atod(*words[3]), FCString::Atod(*words[1]), FCString::Atod(*words[2])) * 100);
    }
    auto* package = NewObject<ULiberaSpawnableAsset>();
    auto* skeletal = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestEqual(TEXT("Three pins"), pins.Num(), 3) || !TestEqual(TEXT("Accept attach.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok) ||
        !TestNotNull(TEXT("SkeletalCube"), skeletal)) return false;

    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    world->InitializeActorsForPlay(FURL());
    world->GetWorldSettings()->NotifyBeginPlay();
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    cameraActor->SetActorLocation(FVector(-1500, 0, 300));

    auto* character = world->SpawnActor<AActor>();
    auto* pose = NewObject<UPoseableMeshComponent>(character);
    pose->SetSkinnedAssetAndUpdate(skeletal);
    character->SetRootComponent(pose);
    pose->RegisterComponent();
    character->SetActorTransform(FTransform(FRotator(0, 30, 0), FVector(200, -100, 50), FVector(2)));
    pose->RefreshBoneTransforms();
    const auto foot = pose->GetSocketTransform(skeletal->GetRefSkeleton().GetBoneName(0));

    const auto spawn = [&](const FVector& location, const FRotator& rotation, AActor* owner)
    {
        auto* effect = ULiberaEffectComponent::SpawnEffectAtLocation(character, package, location, rotation, true, owner);
        if (effect) effect->EffectCameraOverride = camera;
        return TWeakObjectPtr<ULiberaEffectComponent>(effect);
    };
    const auto step = [&]
    {
        ++GFrameCounter; // a tick function runs once per engine frame
        world->Tick(LEVELTICK_All, 1.0f / 60);
        world->SendAllEndOfFrameUpdates();
        LiberaTestFrame::End();
    };
    const auto drawnAt = [&](const TCHAR* what, ULiberaEffectComponent& effect, const FTransform& place)
    {
        TestTrue(FString(what) + TEXT(" stands where it was put"), effect.GetComponentTransform().Equals(place, 0.01));
        auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
        effect.GetNativePrimitiveSortInfo(primitives);
        for (const auto& pin : pins)
        {
            const auto expected = place.TransformPosition(pin);
            TestTrue(FString::Printf(TEXT("%s is drawn there, pin %s (%d primitives)"), what, *pin.ToCompactString(), primitives.Num()),
                primitives.ContainsByPredicate([&](const auto& item) { return item.Kind == TEXT("cpuSprite") && FVector::Distance(item.MeasuredBounds.Origin, expected) < 1; }));
        }
    };

    const auto footPlace = FTransform(foot.Rotator(), foot.GetLocation()); // without the character's scale
    const auto levelPlace = FTransform(FRotator(0, 45, 0), FVector(-300, 250, 40));
    const auto step1 = spawn(footPlace.GetLocation(), footPlace.Rotator(), character);
    const auto level = spawn(levelPlace.GetLocation(), levelPlace.Rotator(), nullptr);
    auto ended = false;
    if (TestTrue(TEXT("Both are made"), step1.IsValid() && level.IsValid()))
    {
        TestTrue(TEXT("The first belongs to the character, and hangs on nothing"), step1->GetOwner() == character && !step1->GetAttachParent());
        TestTrue(TEXT("The second belongs to the level"), level->GetOwner() == world->GetWorldSettings());
        TestTrue(TEXT("Both have begun play and play"), step1->HasBegunPlay() && level->HasBegunPlay() && step1->IsPlaying() && level->IsPlaying());
        for (auto frame = 1; frame <= 10; ++frame)
        {
            character->SetActorTransform(FTransform(FRotator(0, 30 + 9 * frame, 0), FVector(200 + 50 * frame, -100, 50), FVector(2)));
            step();
        }
        drawnAt(TEXT("The character's"), *step1, footPlace);
        drawnAt(TEXT("The level's"), *level, levelPlace);

        character->Destroy();
        step();
        TestTrue(TEXT("The character's effect ends with it"), !step1.IsValid() || (!step1->IsRegistered() && step1->IsOver()));
        TestTrue(TEXT("The level's effect plays on"), level.IsValid() && level->IsPlaying());

        // One that removes itself leaves nothing at the level's actor.
        const auto count = world->GetWorldSettings()->GetComponents().Num();
        character = cameraActor; // the context; the first is gone
        const auto last = spawn(FVector::ZeroVector, FRotator::ZeroRotator, nullptr);
        last->WhenFinished = ELiberaWhenFinished::Destroy;
        step();
        last->Finish(0);
        for (auto frame = 0; frame < 5; ++frame) step();
        TestTrue(TEXT("When Finished = Destroy removes it"), !last.IsValid());
        TestEqual(TEXT("The level's actor has the components it had"), world->GetWorldSettings()->GetComponents().Num(), count);
        ended = true;
    }
    TestNull(TEXT("No world, no effect"), ULiberaEffectComponent::SpawnEffectAtLocation(nullptr, package, FVector::ZeroVector));

    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
    if (ended) TestTrue(TEXT("The level's effect ends with the level"), !level.IsValid() || level->IsOver());
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestTrue(TEXT("Nothing holds it any more"), !level.IsValid(true) && !step1.IsValid(true));
    return !HasAnyErrors();
}
#endif
