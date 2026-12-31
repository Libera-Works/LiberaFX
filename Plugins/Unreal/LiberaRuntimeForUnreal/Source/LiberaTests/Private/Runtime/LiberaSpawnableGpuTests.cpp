#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuVerification.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

namespace
{
TArray<ULiberaGpuEffectRuntime*> FindGpuRuntimes(AActor* actor, bool activeOnly = true)
{
    auto objects = TArray<UObject*>{};
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    auto runtimes = TArray<ULiberaGpuEffectRuntime*>{};
    for (auto object : objects)
    {
        auto runtime = Cast<ULiberaGpuEffectRuntime>(object);
        if (runtime && (!activeOnly || runtime->HasRuntimeState()))
        {
            runtimes.Add(runtime);
        }
    }
    return runtimes;
}

// One game frame (#256): the component tick, then the post-actor tick that advances the shared simulation and
// dispatches the GPU steps, then the render thread. A bare TickComponent only queues the advance.
void AdvanceFrame(UWorld* world, ULiberaEffectComponent* component, float delta)
{
    component->TickComponent(delta, LEVELTICK_All, nullptr);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
    FlushRenderingCommands();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableGpuFixtureTest,
    "Libera.Runtime.Spawnable.GpuFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableGpuFixtureTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSpawnableGpuFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSpawnableGpuFixture"));
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("GPU LFXP fixture loads"), FFileHelper::LoadFileToArray(bytes, *fixture))) return false;
    auto metadata = liberafx::SpawnablePackage{};
    if (!TestTrue(TEXT("GPU package loads"), liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), metadata) ==
        liberafx::Result::Ok && metadata.onStartNodeId.has_value())) return false;
    bytes[28] = 0;
    auto package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("GPU package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSpawnableGpuWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated GPU world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    TestEqual(TEXT("Compiled GPU package starts"), component->Play(), ELiberaRuntimeResult::Ok);
    AddInfo(component->LastError);
    TestEqual(TEXT("One GPU emitter is owned by first child"), component->GetGpuInstanceCount(), 1);
    AdvanceFrame(world, component, 0.5f);
    auto emitters = FindGpuRuntimes(actor);
    if (TestEqual(TEXT("One actual child GPU runtime"), emitters.Num(), 1))
    {
        auto report = FString{};
        TestTrue(TEXT("Actual GPU dispatch and particle readback"), FLiberaGpuVerification::VerifyGpuSmoke(*emitters[0], report));
        AddInfo(report);
        component->TimeScale = 0;
        AdvanceFrame(world, component, 1);
        TestTrue(TEXT("TimeScale zero does not advance GPU time"), FMath::IsNearlyEqual(emitters[0]->GetSimulationTime(), 0.5));
        component->TimeScale = 1;
        component->SetPaused(true);
        AdvanceFrame(world, component, 0.25f);
        TestTrue(TEXT("Public Pause retains a frozen GPU scope"),
            component->IsPaused() && component->GetGpuInstanceCount() == 1 &&
            FMath::IsNearlyEqual(emitters[0]->GetSimulationTime(), 0.5));
        TestEqual(TEXT("Public Play resumes without recreating scopes"), component->Play(), ELiberaRuntimeResult::Ok);
    }
    auto start = FGuid{};
    FGuid::ParseExact(BytesToHex(metadata.onStartNodeId->data(), 16), EGuidFormats::Digits, start);
    TestEqual(TEXT("Second GPU scope spawns at independent time"), component->DispatchNodeSignal(start), ELiberaRuntimeResult::Ok);
    AdvanceFrame(world, component, 0.25f);
    emitters = FindGpuRuntimes(actor);
    TestEqual(TEXT("Independent GPU buffers for both children"), emitters.Num(), 2);
    TestTrue(TEXT("First GPU retains its local time"), emitters.ContainsByPredicate(
        [](const auto* item) { return FMath::IsNearlyEqual(item->GetSimulationTime(), 0.75); }));
    TestTrue(TEXT("Second GPU begins at local zero"), emitters.ContainsByPredicate(
        [](const auto* item) { return FMath::IsNearlyEqual(item->GetSimulationTime(), 0.25); }));
    AdvanceFrame(world, component, 1.25f);
    TestEqual(TEXT("First natural expiry releases only its own GPU"), component->GetGpuInstanceCount(), 1);
    component->Stop();
    TestEqual(TEXT("Stop releases the remaining GPU"), component->LastResult, ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("No GPU instances survive Stop"), component->GetGpuInstanceCount(), 0);
    TestEqual(TEXT("GPU force fixture restarts"), component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("EndRequest dispatches the user's spawn entry, not natural end"),
        component->NotifyEndRequest(start), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Two children before scoped GPU force"), component->GetGpuInstanceCount(), 2);
    if (TestEqual(TEXT("Finite GPU fixture has one template"), static_cast<int32>(metadata.templates.size()), 1))
    {
        auto containerId = FGuid{};
        FGuid::ParseExact(BytesToHex(metadata.templates[0].containerId.data(), 16), EGuidFormats::Digits, containerId);
        TestEqual(TEXT("Scoped force interrupts first GPU owner"),
            component->ForceTerminateChild(containerId, 1), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("Sibling GPU scope remains alive"), component->GetGpuInstanceCount(), 1);
        TestEqual(TEXT("Duplicate scoped force does not release sibling"),
            component->ForceTerminateChild(containerId, 1), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("Sibling still owns one GPU"), component->GetGpuInstanceCount(), 1);
    }
    TestEqual(TEXT("Whole-effect GPU force"), component->Stop(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("No child GPU survives force"), component->GetGpuInstanceCount(), 0);
    TestTrue(TEXT("Forced GPU root is finished"), component->GetState() == ELiberaEffectState::Idle);
    TestEqual(TEXT("Fresh GPU playback after force"), component->Play(), ELiberaRuntimeResult::Ok);
    component->DestroyComponent();
    emitters = FindGpuRuntimes(actor, false);
    TestTrue(TEXT("Component destruction releases owned GPU runtime state"),
        !emitters.ContainsByPredicate([](const auto* item) { return item->HasRuntimeState(); }));
    LiberaTestWorld::Destroy(world);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableRootGpuFixtureTest,
    "Libera.Runtime.Spawnable.RootGpuFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableRootGpuFixtureTest::RunTest(const FString&)
{
    auto fixture = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSpawnableRootGpuFixture="), fixture) || fixture.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSpawnableRootGpuFixture"));
    }
    auto bytes = TArray<uint8>{};
    auto legacy = TArray<uint8>{};
    if (!TestTrue(TEXT("Root GPU fixtures load"), FFileHelper::LoadFileToArray(bytes, *fixture) &&
        FFileHelper::LoadFileToArray(legacy, *FPaths::ChangeExtension(fixture, TEXT("legacy.lfxp"))))) return false;
    auto package = NewObject<ULiberaSpawnableAsset>();
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSpawnableRootGpuWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated root GPU world"), world)) return false;
    auto actor = world->SpawnActor<AActor>();
    auto component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = package;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    // Prerelease (no old-format readers): an older container version is refused when it loads, not at Play.
    TestNotEqual(TEXT("An older GPU package version is refused"), package->SetPackageBytes(legacy), ELiberaRuntimeResult::Ok);
    TestNotEqual(TEXT("The refused package does not play"), component->Play(), ELiberaRuntimeResult::Ok);
    // AutoDestroyWhenIdle follows the 24-byte header and the target engine (u32 length, UTF-8).
    auto automatic = bytes;
    const auto engineLength = bytes.Num() >= 28 ?
        uint32(bytes[24]) | uint32(bytes[25]) << 8 | uint32(bytes[26]) << 16 | uint32(bytes[27]) << 24 : 0u;
    if (!TestTrue(TEXT("The fixture holds AutoDestroyWhenIdle"), engineLength <= 64 && 28 + int32(engineLength) < bytes.Num()))
    {
        LiberaTestWorld::Destroy(world);
        return false;
    }
    // #290: End automatically when idle with GPU particles at the root plays: their longest lifetime is known here
    // (Libera.Runtime.Finish checks the refusal when it is not).
    automatic[28 + engineLength] = 1;
    TestEqual(TEXT("Root auto-idle package loads"), package->SetPackageBytes(automatic), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root GPU auto-idle plays"), component->Play(), ELiberaRuntimeResult::Ok);
    AdvanceFrame(world, component, 0.25f);
    TestTrue(TEXT("The emitting root stays"), component->IsPlaying() && component->GetState() != ELiberaEffectState::Finished);
    component->Stop();
    TestEqual(TEXT("No root GPU scope remains before the manual package"), component->GetGpuInstanceCount(), 0);
    TestEqual(TEXT("Manual root GPU package loads"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Manual root GPU starts"), component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root owns one GPU scope without children"), component->GetGpuInstanceCount(), 1);
    AdvanceFrame(world, component, 0.25f);
    auto emitters = FindGpuRuntimes(actor);
    TestEqual(TEXT("One actual root GPU runtime"), emitters.Num(), 1);
    auto standaloneAsset = emitters.Num() == 1 ? emitters[0]->Effect.Get() : nullptr;
    if (emitters.Num() == 1)
    {
        auto report = FString{};
        TestTrue(TEXT("Root GPU dispatch produces live particles"), FLiberaGpuVerification::VerifyGpuSmoke(*emitters[0], report));
        AddInfo(report);
    }
    TestEqual(TEXT("Natural end retires root GPU"), component->Finish(0), ELiberaRuntimeResult::Ok);
    // #290: over by the game's call, so Ending until the next frame has delivered its last Signals (game-api.md 2.6).
    TestTrue(TEXT("Manual root ends"), component->GetState() == ELiberaEffectState::Ending);
    TestEqual(TEXT("No GPU scope survives root completion"), component->GetGpuInstanceCount(), 0);
    AdvanceFrame(world, component, 0.25f);
    TestTrue(TEXT("Manual root naturally finishes"), component->GetState() == ELiberaEffectState::Finished);
    component->Stop();
    TestEqual(TEXT("Root GPU force fixture restarts"), component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root GPU exists before force"), component->GetGpuInstanceCount(), 1);
    TestEqual(TEXT("Whole-effect force immediately retires root GPU"),
        component->Stop(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root GPU no longer renders after force"), component->GetGpuInstanceCount(), 0);
    TestTrue(TEXT("Root force disables playback"), component->GetState() == ELiberaEffectState::Idle);
    TestEqual(TEXT("Duplicate root GPU force succeeds"), component->Stop(), ELiberaRuntimeResult::Ok);
    component->Stop();
    if (TestNotNull(TEXT("The compiled root supplied a reusable GPU asset"), standaloneAsset))
    {
        TestEqual(TEXT("Assign the same emitter as a standalone effect"),
            component->SetGpuEffect(standaloneAsset), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("Standalone GPU starts"), component->Play(), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("Standalone GPU owns one active state"), component->GetGpuInstanceCount(), 1);
        // #162: the standalone GPU path runs in effect space (metres) and reaches the world through the component's
        // basis, like spawnables: a 1 x 2 x 3 m framing box is that many metres in host units around the actor.
        const auto standalone = FindGpuRuntimes(actor);
        if (TestEqual(TEXT("One standalone GPU runtime"), standalone.Num(), 1))
        {
            standalone[0]->LocalPreviewBounds = FBox(FVector::ZeroVector, FVector(1, 2, 3));
            double corner[3]{1, 2, 3};
            const auto basis = liberafx::CoordinateBasis{{component->EffectAxes.X, component->EffectAxes.Y,
                component->EffectAxes.Z}, component->HostUnitsPerMetre};
            TestTrue(TEXT("The component's basis converts"), liberafx::convertCoordinates(basis,
                liberafx::SpatialValueKind::Position, true, corner, 3, corner) == liberafx::Result::Ok);
            const auto hostCorner = FVector(corner[0], corner[1], corner[2]);
            const auto expected = FBox(hostCorner.ComponentMin(FVector::ZeroVector),
                hostCorner.ComponentMax(FVector::ZeroVector)).ShiftBy(actor->GetActorLocation());
            auto bounds = FBox(ForceInit);
            TestTrue(TEXT("Standalone GPU framing bounds"), standalone[0]->GetPreviewBounds(bounds));
            TestTrue(FString::Printf(TEXT("Standalone GPU bounds are in host units (%s, expected %s)"),
                *bounds.ToString(), *expected.ToString()),
                bounds.Min.Equals(expected.Min, 1e-3) && bounds.Max.Equals(expected.Max, 1e-3));
            standalone[0]->LocalPreviewBounds = FBox(ForceInit);
        }
        component->SetPaused(true);
        TestEqual(TEXT("Standalone pause retains its active state"), component->GetGpuInstanceCount(), 1);
        component->Stop();
        TestEqual(TEXT("Standalone Stop no longer counts a cached but retired runtime"),
            component->GetGpuInstanceCount(), 0);
    }
    LiberaTestWorld::Destroy(world);
    return true;
}

#endif
