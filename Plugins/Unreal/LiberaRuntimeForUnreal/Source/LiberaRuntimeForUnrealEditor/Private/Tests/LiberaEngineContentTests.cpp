#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "UObject/UnrealType.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "Engine/Engine.h"

// #164 engine content (fixtures: `CommentImageSmokeTests --engine-content-fixtures <dir>`, -LiberaEngineContentFixtures).
namespace LiberaEngineContentTests_detail
{
UWorld* CreateTestWorld()
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    return UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
}

void Step(UWorld* world, ULiberaSpawnableComponent* effect)
{
    effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
    effect->UpdateOwnerPresentation();
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    LiberaTestFrame::End();
}

// Effect (x, y, z) metres is Unreal (z, x, y) x 100 cm.
FVector ToHost(const TArray<double>& effect) { return FVector(effect[2], effect[0], effect[1]) * 100; }
}

// An effect attached to a bone of an animated character: attach.lfxp holds three one-particle systems, each pinned to
// a point of its owner (Owner Matrix -> Draw Matrix). In Unreal the owner is the root of the actor that holds the Libera
// component, so the effect's actor is attached to the root bone (as a socket) of a Poseable Mesh with the engine's
// SkeletalCube, as a game attaches a Libera Effect Actor to a character's socket. While it plays, the character moves,
// turns and has scale 2, and the bone moves and turns in component space. Each pin's CPU sprite box must be centred on
// the effect actor's world transform (the socket's) applied to its local point: the effect follows the bone, its
// rotation and scale, every frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineContentSocketAttachTest, "Libera.Runtime.EngineContent.SocketAttach",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEngineContentSocketAttachTest::RunTest(const FString&)
{
    using namespace LiberaEngineContentTests_detail;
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
    // The effect's own actor hangs on the bone (keeping its zero relative transform).
    auto* effectActor = world->SpawnActor<AActor>();
    auto* effectRoot = NewObject<USceneComponent>(effectActor);
    effectActor->SetRootComponent(effectRoot);
    effectRoot->RegisterComponent();
    effectActor->AttachToComponent(pose, FAttachmentTransformRules::KeepRelativeTransform, bone);
    TestTrue(TEXT("The effect actor hangs on the bone"), effectRoot->GetAttachSocketName() == bone);
    auto* effect = NewObject<ULiberaSpawnableComponent>(effectActor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectCameraOverride = camera;
    effectActor->AddInstanceComponent(effect);
    effect->RegisterComponent();

    // Pose the character for a frame: actor place, yaw and scale 2; the bone raised and turned in component space.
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
        Step(world, effect);
    }
    TestTrue(*FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());

    // The engine's side first: the effect actor sits on the bone, turned and scaled with it.
    const auto socket = pose->GetSocketTransform(bone);
    const auto placed = effectRoot->GetComponentTransform();
    AddInfo(FString::Printf(TEXT("Bone %s: %s; component %s"), *bone.ToString(), *socket.ToString(), *placed.ToString()));
    TestTrue(TEXT("The effect actor follows the bone (location)"), placed.GetLocation().Equals(socket.GetLocation(), 0.01));
    TestTrue(TEXT("The effect actor follows the bone (rotation)"), placed.GetRotation().Equals(socket.GetRotation(), 1e-4));
    TestTrue(TEXT("The effect actor has the character's scale 2"), placed.GetScale3D().Equals(FVector(2), 1e-4));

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
        TestTrue(*FString::Printf(TEXT("Pin (%g, %g, %g) m is drawn on the bone, turned and scaled with it"), pin[0], pin[1], pin[2]),
            nearest < 1.0);
    }
    return !HasAnyErrors();
}

// Particles that ride an Engine Spline: spline-follow.lfxp is CurveFixtures.Orbit on the Engine Spline slot "Rail" with Follow
// Curve at 1/16 of the loop a second and no orbit radius. A Spline Component on the actor is a closed circle of radius
// 300 cm; the 8 particles are born on the effect's 45 degree grid of that circle and after 60 frames of 1/60 s each has
// ridden 22.5 degrees along it (the grid offset in spline-follow.txt), still on the circle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineContentSplineFollowTest, "Libera.Runtime.EngineContent.SplineFollow",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEngineContentSplineFollowTest::RunTest(const FString&)
{
    using namespace LiberaEngineContentTests_detail;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineContentFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineContentFixtures"));
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read spline-follow.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("spline-follow.txt")))) ||
        !TestTrue(TEXT("Read spline-follow.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("spline-follow.lfxp")))))
        return false;
    FGuid system;
    int32 particles = 0, frames = 0;
    double radius = 0, shift = 0;
    for (const auto& line : lines)
    {
        TArray<FString> words;
        line.ParseIntoArrayWS(words);
        if (words.Num() == 2 && words[0] == TEXT("system")) FGuid::Parse(words[1], system);
        if (words.Num() == 5 && words[0] == TEXT("follow"))
        {
            particles = FCString::Atoi(*words[1]);
            radius = FCString::Atod(*words[2]);
            frames = FCString::Atoi(*words[3]);
            shift = FCString::Atod(*words[4]);
        }
    }
    if (!TestTrue(TEXT("spline-follow.txt names the system and the ride"), system.IsValid() && particles > 0 && frames > 0)) return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept spline-follow.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* world = CreateTestWorld();
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    // A closed circle, radius in cm: Hermite tangents 3 x the Bezier handle (0.5523 r), as Tests/Engines/point_set_engine_spline.py.
    auto* spline = NewObject<USplineComponent>(actor);
    spline->SetupAttachment(root);
    spline->RegisterComponent();
    spline->ClearSplinePoints(false);
    const auto r = radius * 100, tangent = 3 * 0.5522847 * r;
    const FVector points[] = {{r, 0, 0}, {0, r, 0}, {-r, 0, 0}, {0, -r, 0}};
    const FVector directions[] = {{0, 1, 0}, {-1, 0, 0}, {0, -1, 0}, {1, 0, 0}};
    for (auto index = 0; index < 4; ++index) spline->AddSplinePoint(points[index], ESplineCoordinateSpace::Local, false);
    spline->SetClosedLoop(true, false);
    for (auto index = 0; index < 4; ++index)
        spline->SetTangentsAtSplinePoint(index, directions[index] * tangent, directions[index] * tangent, ESplineCoordinateSpace::Local, false);
    spline->UpdateSpline();
    actor->AddInstanceComponent(spline);
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(-1000, 0, 100));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    ON_SCOPE_EXIT { effect->Stop(); };

    // The angle of each particle round the circle (effect XZ plane), and how far it sits off the 45 degree grid.
    const auto read = [&](TArray<double>& offsets) -> bool
    {
        liberafx::CpuParticleSnapshot snapshots[64];
        SIZE_T count = 0;
        if (!TestEqual(TEXT("Read CPU particles"), effect->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr,
                UE_ARRAY_COUNT(snapshots), count), ELiberaRuntimeResult::Ok) ||
            !TestEqual(TEXT("Every particle is alive"), static_cast<int32>(count), particles))
            return false;
        offsets.Reset();
        for (SIZE_T i = 0; i < count; ++i)
        {
            const auto* p = snapshots[i].position;
            if (!TestTrue(*FString::Printf(TEXT("Particle %d (%f, %f, %f) is on the circle"), static_cast<int32>(i), p[0], p[1], p[2]),
                    FMath::Abs(FMath::Sqrt(p[0] * p[0] + p[2] * p[2]) - radius) < 0.05 && FMath::Abs(p[1]) < 0.01))
                return false;
            const auto angle = FMath::RadiansToDegrees(FMath::Atan2(static_cast<double>(p[2]), static_cast<double>(p[0])));
            const auto offset = FMath::Fmod(FMath::Fmod(angle, 45.0) + 45, 45.0);
            offsets.Add(FMath::Min(offset, 45 - offset));
        }
        return true;
    };
    Step(world, effect);
    TArray<double> born, rode;
    if (!read(born)) return false;
    for (auto frame = 1; frame <= frames; ++frame) Step(world, effect);
    if (!read(rode)) return false;
    AddInfo(FString::Printf(TEXT("Grid offsets at birth %s, after %d frames %s (expected %g)"),
        *FString::JoinBy(born, TEXT(" "), [](double v) { return FString::SanitizeFloat(v); }), frames,
        *FString::JoinBy(rode, TEXT(" "), [](double v) { return FString::SanitizeFloat(v); }), shift));
    for (auto i = 0; i < born.Num(); ++i)
    {
        TestTrue(*FString::Printf(TEXT("Particle %d is born on the 45 degree grid"), i), born[i] < 1);
        TestTrue(*FString::Printf(TEXT("Particle %d has ridden %g degrees along the spline"), i, shift), FMath::Abs(rode[i] - shift) < 2);
    }
    return !HasAnyErrors();
}
// Game-side use from Blueprint: the Libera Effect component's game calls go through the Blueprint VM (UFunction +
// ProcessEvent, as a Blueprint graph calls them), not C++. Every call a game needs to play, stop, pass values and fire
// signals is BlueprintCallable, and Play, Send Signal Location (cm converted once) and Stop work through
// reflection with the #196 fixture (SignalValueGameIo.lfxp, -LiberaSignalValueFixture): one firing spawns one instance
// whose value is the location in effect metres.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineContentBlueprintCallsTest, "Libera.Runtime.EngineContent.BlueprintCalls",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEngineContentBlueprintCallsTest::RunTest(const FString&)
{
    using namespace LiberaEngineContentTests_detail;
    const TCHAR* calls[] = {TEXT("Play"), TEXT("Restart"), TEXT("SetPaused"), TEXT("Stop"), TEXT("GetState"),
        TEXT("IsPlaying"), TEXT("IsPaused"), TEXT("GetEffectTime"), TEXT("SetTimeScale"), TEXT("GetGameIoPorts"), TEXT("SetPropertyFloat"),
        TEXT("SetPropertyBool"), TEXT("SetPropertyColor"), TEXT("GetPropertyValues"), TEXT("GetPropertyFloat"), TEXT("GetPropertyBool"),
        TEXT("GetPropertyColor"), TEXT("GetPropertyLocation"), TEXT("GetPropertyTransform"), TEXT("ClearProperty"), TEXT("Prewarm"),
        TEXT("Finish"), TEXT("SetPackage"),
        TEXT("SendSignal"), TEXT("SendSignalFloat"), TEXT("SendSignalValues"), TEXT("SendSignalColor"),
        TEXT("SendSignalLocation"), TEXT("SendSignalTransform"), TEXT("SetPropertyValues"), TEXT("SetPropertyLocation"),
        TEXT("SetPropertyTransform"), TEXT("GetInstanceTarget"), TEXT("SetInstanceProperty"), TEXT("FireInstanceSignal"),
        TEXT("FireInstanceSignalWithValues"), TEXT("ReportOwnerJump"), TEXT("ConvertEffectToWorld")};
    for (const auto* name : calls)
    {
        const auto* function = ULiberaEffectComponent::StaticClass()->FindFunctionByName(name);
        TestTrue(*FString::Printf(TEXT("%s is BlueprintCallable"), name), function && function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
    }
    FString fixture;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSignalValueFixture="), fixture) || fixture.IsEmpty())
    {
        AddWarning(TEXT("Signal value fixture not supplied; pass -LiberaSignalValueFixture=<SignalValueGameIo.lfxp> to play through Blueprint."));
        return !HasAnyErrors();
    }
    TArray<uint8> packageBytes, containerBytes;
    FGuid containerId;
    if (!TestTrue(TEXT("Signal value package and container identity load"), FFileHelper::LoadFileToArray(packageBytes, *fixture) &&
            FFileHelper::LoadFileToArray(containerBytes, *FPaths::ChangeExtension(fixture, TEXT("container"))) && containerBytes.Num() == 16) ||
        !TestTrue(TEXT("Container identity parses"), FGuid::ParseExact(BytesToHex(containerBytes.GetData(), 16), EGuidFormats::Digits, containerId)))
        return false;
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept SignalValueGameIo.lfxp"), asset->SetPackageBytes(packageBytes), ELiberaRuntimeResult::Ok)) return false;
    auto* world = CreateTestWorld();
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();

    // A Blueprint call: the function's parameter block, filled by name, run by ProcessEvent; returns the Result.
    const auto call = [&](const TCHAR* name, TFunctionRef<void(UFunction*, uint8*)> fill) -> int32
    {
        auto* function = component->FindFunction(name);
        if (!function) return -1;
        TArray<uint8> parameters;
        parameters.SetNumZeroed(FMath::Max<int32>(function->ParmsSize, 1));
        for (TFieldIterator<FProperty> it(function); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
            it->InitializeValue_InContainer(parameters.GetData());
        fill(function, parameters.GetData());
        component->ProcessEvent(function, parameters.GetData());
        auto result = 0;
        if (const auto* returned = function->GetReturnProperty())
            result = *returned->ContainerPtrToValuePtr<uint8>(parameters.GetData());
        for (TFieldIterator<FProperty> it(function); it && it->HasAnyPropertyFlags(CPF_Parm); ++it)
            it->DestroyValue_InContainer(parameters.GetData());
        return result;
    };
    const auto ok = static_cast<int32>(ELiberaRuntimeResult::Ok);
    const auto played = call(TEXT("Play"), [](UFunction*, uint8*) {});
    if (!TestEqual(TEXT("Play through Blueprint"), played, ok)) return false;
    const auto fired = call(TEXT("SendSignalLocation"), [](UFunction* function, uint8* parameters)
    {
        *function->FindPropertyByName(TEXT("name"))->ContainerPtrToValuePtr<FString>(parameters) = TEXT("hit");
        *function->FindPropertyByName(TEXT("location"))->ContainerPtrToValuePtr<FVector>(parameters) = FVector(100, 200, 300);
    });
    TestEqual(TEXT("Send Signal Location through Blueprint"), fired, ok);
    const auto plain = call(TEXT("SendSignal"), [](UFunction* function, uint8* parameters)
    {
        *function->FindPropertyByName(TEXT("name"))->ContainerPtrToValuePtr<FString>(parameters) = TEXT("hit");
    });
    TestEqual(TEXT("A valued signal fired without its value is refused through Blueprint too"), plain,
        static_cast<int32>(ELiberaRuntimeResult::InvalidValueType));
    component->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60.0f);
    LiberaTestFrame::End();
    TArray<int64> generations, instances;
    for (auto instanceId = int64{1}; instanceId <= 64; ++instanceId)
    {
        auto generation = int64{0};
        if (component->GetInstanceTarget(containerId, instanceId, generation) == ELiberaRuntimeResult::Ok)
        {
            generations.Add(generation);
            instances.Add(instanceId);
        }
    }
    if (TestEqual(TEXT("The Blueprint firing spawned one instance"), instances.Num(), 1))
    {
        TArray<double> values;
        TestEqual(TEXT("Read the spawned instance's value"), component->GetInstanceProperty(generations[0], containerId, instances[0],
            TEXT("at"), values), ELiberaRuntimeResult::Ok);
        // Unreal (100, 200, 300) cm is effect (2, 3, 1) m.
        TestTrue(TEXT("The instance has the firing's location in effect metres"), values.Num() == 3 &&
            FMath::IsNearlyEqual(values[0], 2.0, 1e-6) && FMath::IsNearlyEqual(values[1], 3.0, 1e-6) && FMath::IsNearlyEqual(values[2], 1.0, 1e-6));
    }
    call(TEXT("Stop"), [](UFunction*, uint8*) {});
    TestNotEqual(TEXT("Stop through Blueprint stops the effect: it takes no more signals"),
        component->SendSignalFloat(TEXT("ping"), 1.5), ELiberaRuntimeResult::Ok);
    return !HasAnyErrors();
}
#endif
