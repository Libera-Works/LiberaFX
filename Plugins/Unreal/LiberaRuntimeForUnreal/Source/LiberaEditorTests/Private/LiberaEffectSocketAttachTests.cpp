#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Engine/Engine.h"

// #209: a Libera Effect is a scene component, so it attaches straight to a socket or bone, like the engine's own effect
// components. Same fixture and expectations as Libera.Runtime.EngineContent.SocketAttach (#164: attach.lfxp, three
// one-particle systems pinned to points of their owner), but there is no second actor: Spawn Libera Effect Attached puts
// the Libera Effect on the character's root bone with a relative offset. While the character moves, turns and has scale 2
// and the bone moves and turns, each pin's CPU sprite box must be centred on the Libera Effect's own world transform
// (bone x offset) applied to its local point. Unattached, a runtime-created Libera Effect keeps the actor's root as owner.
namespace LiberaEffectSocketAttachTests_detail
{
UWorld* CreateTestWorld()
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    return UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
}

// Effect (x, y, z) metres is Unreal (z, x, y) x 100 cm.
FVector ToHost(const TArray<double>& effect) { return FVector(effect[2], effect[0], effect[1]) * 100; }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEffectSocketAttachDirectTest, "Libera.Runtime.EngineContent.SocketAttachDirect",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEffectSocketAttachDirectTest::RunTest(const FString&)
{
    using namespace LiberaEffectSocketAttachTests_detail;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineContentFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineContentFixtures"));
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read attach.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("attach.txt")))) ||
        !TestTrue(TEXT("Read attach.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("attach.lfxp")))))
        return false;
    auto frames = 0;
    TArray<TArray<double>> pins;
    for (const auto& line : lines)
    {
        TArray<FString> words;
        line.ParseIntoArrayWS(words);
        if (words.Num() == 2 && words[0] == TEXT("frames")) frames = FCString::Atoi(*words[1]);
        if (words.Num() == 4 && words[0] == TEXT("pin")) pins.Add({FCString::Atod(*words[1]), FCString::Atod(*words[2]), FCString::Atod(*words[3])});
    }
    if (!TestTrue(TEXT("attach.txt names the frames and three pins"), frames > 0 && pins.Num() == 3)) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept attach.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* skeletal = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestNotNull(TEXT("SkeletalCube"), skeletal)) return false;

    auto* world = CreateTestWorld();
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    cameraActor->SetActorLocation(FVector(-1500, 0, 300));

    auto* actor = world->SpawnActor<AActor>();
    auto* pose = NewObject<UPoseableMeshComponent>(actor);
    pose->SetSkinnedAssetAndUpdate(skeletal);
    actor->SetRootComponent(pose);
    pose->RegisterComponent();
    const auto bone = skeletal->GetRefSkeleton().GetBoneName(0);
    const auto boneStart = pose->GetBoneLocationByName(bone, EBoneSpaces::ComponentSpace);
    // The Libera Effect itself hangs on the bone, 20 cm along the bone's Z and turned 45 degrees: no second actor.
    const auto offset = FTransform(FRotator(0, 45, 0), FVector(0, 0, 20));
    auto* effect = ULiberaEffectComponent::SpawnEffectAttached(package, pose, bone, offset.GetLocation(), offset.Rotator(), false);
    if (!TestNotNull(TEXT("Spawn Libera Effect Attached"), effect)) return false;
    TestTrue(TEXT("The Libera Effect hangs on the bone"), effect->GetAttachParent() == pose && effect->GetAttachSocketName() == bone);
    effect->SetComponentTickEnabled(false);
    effect->EffectCameraOverride = camera;

    const auto poseFrame = [&](int32 frame)
    {
        const auto t = frame / 60.0;
        actor->SetActorTransform(FTransform(FRotator(0, 30 + 90 * t, 0), FVector(200 + 300 * t, -100, 50), FVector(2)));
        pose->SetBoneLocationByName(bone, boneStart + FVector(0, 0, 100 + 60 * t), EBoneSpaces::ComponentSpace);
        pose->SetBoneRotationByName(bone, FRotator(0, 0, 20 + 40 * t), EBoneSpaces::ComponentSpace);
        pose->RefreshBoneTransforms();
    };
    poseFrame(0);
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT { effect->Stop(); };
    for (auto frame = 1; frame <= frames; ++frame)
    {
        poseFrame(frame);
        effect->TickComponent(1.0f / 60, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        LiberaTestFrame::End();
    }
    TestTrue(*FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());

    // The engine's side first: the Libera Effect sits on the bone with its offset, turned and scaled with it.
    const auto socket = pose->GetSocketTransform(bone);
    const auto placed = effect->GetComponentTransform();
    const auto expectedPlace = offset * socket;
    AddInfo(FString::Printf(TEXT("Bone %s: %s; Libera Effect %s"), *bone.ToString(), *socket.ToString(), *placed.ToString()));
    TestTrue(TEXT("The Libera Effect follows the bone with its offset (location)"),
             placed.GetLocation().Equals(expectedPlace.GetLocation(), 0.01));
    TestTrue(TEXT("The Libera Effect follows the bone with its offset (rotation)"),
             placed.GetRotation().Equals(expectedPlace.GetRotation(), 1e-4));
    TestTrue(TEXT("The Libera Effect has the character's scale 2"), placed.GetScale3D().Equals(FVector(2), 1e-4));

    TArray<FLiberaNativePrimitiveSortInfo> primitives;
    effect->GetNativePrimitiveSortInfo(primitives);
    TArray<FVector> centres;
    for (const auto& primitive : primitives)
        if (primitive.Kind == TEXT("cpuSprite")) centres.Add(primitive.MeasuredBounds.Origin);
    if (!TestEqual(TEXT("Three CPU sprite primitives (one per pin)"), centres.Num(), 3)) return false;
    for (const auto& pin : pins)
    {
        const auto expected = placed.TransformPosition(ToHost(pin));
        auto nearest = TNumericLimits<double>::Max();
        for (const auto& centre : centres) nearest = FMath::Min(nearest, FVector::Distance(centre, expected));
        AddInfo(FString::Printf(TEXT("Pin (%g, %g, %g) m: expected %s cm, nearest box centre %.3f cm away"), pin[0], pin[1], pin[2],
            *expected.ToString(), nearest));
        TestTrue(*FString::Printf(TEXT("Pin (%g, %g, %g) m is drawn on the Libera Effect on the bone"), pin[0], pin[1], pin[2]),
            nearest < 1.0);
    }
    return !HasAnyErrors();
}
#endif
