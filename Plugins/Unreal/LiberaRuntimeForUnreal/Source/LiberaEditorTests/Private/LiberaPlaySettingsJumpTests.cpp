#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Components/LiberaEffectPlayPrivate.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "LiberaGpuVerification.h"
#include "LiberaTestGpu.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHIGlobals.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"

// As Libera.Runtime.SettingsWhilePlaying, for what counts as a jump of the owner: each of these settings counts in the next frame.
// owner-jump.lfxp (Tests/EmitterDeltaFixtures.cs) has one GPU particle, whose Color is (jumps so far, kind of the last one).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPlayJumpSettingsTest, "Libera.Runtime.JumpSettingsWhilePlaying",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPlayJumpSettingsTest::RunTest(const FString&)
{
    using namespace LiberaGameApiTest;
    auto folder = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineTestsFixtures="), folder)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineTestsFixtures"));
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("A GPU particle counts the jumps."));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto scene = FGameScene{*this};
    scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(scene.World);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(scene.World);
        GEngine->DestroyWorldContext(scene.World);
    };
    auto* package = scene.Read(FPaths::Combine(folder, TEXT("emitter-delta/owner-jump.lfxp")), true);
    if (!package) return false;
    scene.Place(package);
    auto& effect = *scene.Effect;
    auto* camera = NewObject<UCameraComponent>(scene.World->SpawnActor<AActor>());
    effect.EffectCameraOverride = camera;
    effect.CameraCutDistance = 0;
    effect.TeleportDistance = 0;
    effect.bDetectReattach = false;
    effect.bDetectCameraCut = false;
    if (!scene.Play()) return false;
    scene.Step(5);

    // After the next frame: the jumps so far, and the kind of the last one.
    const auto expect = [&](const TCHAR* what, int32 jumps, int32 kind)
    {
        scene.Step();
        auto state = TArray<uint8>{};
        auto report = FString{};
        const auto runtimes = LiberaTestGpu::Runtimes(scene.Actor);
        if (!TestEqual(*FString::Printf(TEXT("%s: one GPU system"), what), runtimes.Num(), 1)) return;
        if (!FLiberaGpuVerification::ReadParticles(*runtimes[0], 8192, state, report)) return AddError(FString::Printf(TEXT("%s: %s"), what, *report));
        for (auto slot = 0; slot < state.Num() / static_cast<int32>(liberafx::gpu::kLbGpuFullParticleBytes); ++slot)
            if (const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), slot); particle.alive)
            {
                TestEqual(*FString::Printf(TEXT("%s: jumps"), what), FMath::RoundToInt(particle.color[0]), jumps);
                TestEqual(*FString::Printf(TEXT("%s: kind"), what), FMath::RoundToInt(particle.color[1]), kind);
                return;
            }
        AddError(FString::Printf(TEXT("%s: no particle lives"), what));
    };
    const auto five = FVector(500, 0, 0); // 5 m

    scene.Actor->AddActorWorldOffset(five);
    expect(TEXT("No Teleport Distance"), 0, 0);
    effect.TeleportDistance = 2;
    scene.Actor->AddActorWorldOffset(five);
    expect(TEXT("Teleport Distance counts in the next frame"), 1, -2);
    effect.TeleportDistance = 6;
    scene.Actor->AddActorWorldOffset(five);
    expect(TEXT("A longer Teleport Distance"), 1, -2);

    auto* parent = scene.World->SpawnActor<AActor>();
    parent->SetRootComponent(NewObject<USceneComponent>(parent));
    parent->GetRootComponent()->RegisterComponent();
    scene.Actor->AttachToActor(parent, FAttachmentTransformRules::KeepWorldTransform);
    expect(TEXT("Detect Reattach is off"), 1, -2);
    effect.bDetectReattach = true;
    expect(TEXT("Detect Reattach says nothing about the past"), 1, -2);
    scene.Actor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    expect(TEXT("Detect Reattach counts in the next frame"), 2, -1);
    effect.bDetectReattach = false;
    scene.Actor->AttachToActor(parent, FAttachmentTransformRules::KeepWorldTransform);
    expect(TEXT("Detect Reattach is off again"), 2, -1);

    effect.bDetectCameraCut = true;
    camera->AddWorldOffset(five);
    expect(TEXT("No Camera Cut Distance"), 2, -1);
    effect.CameraCutDistance = 2;
    camera->AddWorldOffset(five);
    expect(TEXT("Camera Cut Distance counts in the next frame"), 3, -3);
    effect.bDetectCameraCut = false;
    camera->AddWorldOffset(five);
    expect(TEXT("Detect Camera Cut is off"), 3, -3);
    effect.bDetectCameraCut = true;
    camera->AddWorldOffset(five);
    expect(TEXT("Detect Camera Cut counts in the next frame"), 4, -3);
    TestTrue(*FString::Printf(TEXT("No error (%s)"), *effect.LastError), effect.LastError.IsEmpty());
    effect.Stop();
    return true;
}
#endif
