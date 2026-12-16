#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "liberafx/LbSpawnablePackage.h"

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
        TestTrue(TEXT("Actual GPU dispatch and particle readback"), emitters[0]->VerifyGpuSmoke(report));
        AddInfo(report);
        component->PlayRate = 0;
        AdvanceFrame(world, component, 1);
        TestTrue(TEXT("PlayRate zero does not advance GPU time"), FMath::IsNearlyEqual(emitters[0]->GetSimulationTime(), 0.5));
        component->PlayRate = 1;
        component->Pause();
        AdvanceFrame(world, component, 0.25f);
        TestTrue(TEXT("Public Pause retains a frozen GPU scope"),
            !component->bIsPlaying && component->GetGpuInstanceCount() == 1 &&
            FMath::IsNearlyEqual(emitters[0]->GetSimulationTime(), 0.5));
        TestEqual(TEXT("Public Play resumes without recreating scopes"), component->Play(false), ELiberaRuntimeResult::Ok);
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
    TestEqual(TEXT("Whole-effect GPU force"), component->ForceTerminate(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("No child GPU survives force"), component->GetGpuInstanceCount(), 0);
    TestTrue(TEXT("Forced GPU root is finished"), component->bRootFinished && !component->bIsPlaying);
    TestEqual(TEXT("Fresh GPU playback after force"), component->Play(), ELiberaRuntimeResult::Ok);
    component->DestroyComponent();
    emitters = FindGpuRuntimes(actor, false);
    TestTrue(TEXT("Component destruction releases owned GPU runtime state"),
        !emitters.ContainsByPredicate([](const auto* item) { return item->HasRuntimeState(); }));
    world->DestroyWorld(false);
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
        world->DestroyWorld(false);
        return false;
    }
    // AutoDestroyWhenIdle on a GPU root: only a root that keeps itself alive while it can emit (the compiler sets the
    // keep-alive then) has a defined drain; without it the adapter refuses to play.
    automatic[28 + engineLength] = 1;
    auto automaticMetadata = liberafx::SpawnablePackage{};
    TestTrue(TEXT("Root auto-idle package loads in Core"), liberafx::loadSpawnablePackage(
        automatic.GetData(), automatic.Num(), automaticMetadata) == liberafx::Result::Ok);
    TestEqual(TEXT("Root auto-idle package loads"), package->SetPackageBytes(automatic), ELiberaRuntimeResult::Ok);
    if (automaticMetadata.dynamicEmissionKeepAlive)
    {
        TestEqual(TEXT("Root GPU auto-idle with the emission keep-alive plays"), component->Play(), ELiberaRuntimeResult::Ok);
        AdvanceFrame(world, component, 0.25f);
        TestTrue(TEXT("The keep-alive holds the emitting root"), component->bIsPlaying && !component->bRootFinished);
        component->Stop();
    }
    else
    {
        TestEqual(TEXT("Root GPU rejects undefined auto-idle draining"), component->Play(), ELiberaRuntimeResult::UnsupportedBinary);
        TestTrue(TEXT("Auto-idle rejection is actionable"), component->LastError.Contains(TEXT("AutoDestroyWhenIdle")));
    }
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
        TestTrue(TEXT("Root GPU dispatch produces live particles"), emitters[0]->VerifyGpuSmoke(report));
        AddInfo(report);
    }
    TestEqual(TEXT("Natural end retires root GPU"), component->RequestNaturalEnd(), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("Manual root naturally finishes"), component->bRootFinished);
    TestEqual(TEXT("No GPU scope survives root completion"), component->GetGpuInstanceCount(), 0);
    component->Stop();
    TestEqual(TEXT("Root GPU force fixture restarts"), component->Play(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root GPU exists before force"), component->GetGpuInstanceCount(), 1);
    TestEqual(TEXT("Whole-effect force immediately retires root GPU"),
        component->ForceTerminate(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("Root GPU no longer renders after force"), component->GetGpuInstanceCount(), 0);
    TestTrue(TEXT("Root force disables playback"), component->bRootFinished && !component->bIsPlaying);
    TestEqual(TEXT("Duplicate root GPU force succeeds"), component->ForceTerminate(), ELiberaRuntimeResult::Ok);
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
        component->Pause();
        TestEqual(TEXT("Standalone pause retains its active state"), component->GetGpuInstanceCount(), 1);
        component->Stop();
        TestEqual(TEXT("Standalone Stop no longer counts a cached but retired runtime"),
            component->GetGpuInstanceCount(), 0);
    }
    world->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableFluidFixtureTest,
    "Libera.Runtime.Spawnable.Fluid2DCompilerFixtures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableFluidFixtureTest::RunTest(const FString&)
{
    auto fixtureDirectory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidFixtures="), fixtureDirectory) ||
        fixtureDirectory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluidFixtures"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid2D fixture playback requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false,
        FName(TEXT("LiberaSpawnableFluid2DWorld")), nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated compiled-fluid playback world"), world)) return false;

    auto runFixture = [this, world, &fixtureDirectory](const TCHAR* name, bool expectParticle,
        bool expectTemplateFluid)
    {
        auto packagePath = FPaths::Combine(fixtureDirectory, FString(name) + TEXT(".lfxp"));
        auto bytes = TArray<uint8>{};
        if (!TestTrue(FString::Printf(TEXT("%s compiler package reads"), name),
            FFileHelper::LoadFileToArray(bytes, *packagePath))) return false;
        auto metadata = liberafx::SpawnablePackage{};
        if (!TestTrue(FString::Printf(TEXT("%s native package validates"), name),
            liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), metadata) ==
                liberafx::Result::Ok)) return false;

        auto asset = NewObject<ULiberaSpawnableAsset>();
        const auto importResult = asset->SetPackageBytes(bytes);
        if (importResult != ELiberaRuntimeResult::Ok)
        {
            AddError(FString::Printf(TEXT("%s SetPackageBytes returned %d (root snapshots=%llu bytes, root manifest=%llu bytes, templates=%d)"),
                name, static_cast<int32>(importResult),
                static_cast<uint64>(metadata.rootGpuContainersJson.size()),
                static_cast<uint64>(metadata.rootGpuProgramsJson.size()),
                static_cast<int32>(metadata.templates.size())));
            for (auto index = 0; index < static_cast<int32>(metadata.templates.size()); ++index)
                AddInfo(FString::Printf(TEXT("%s template%d GPU snapshot/manifest bytes=%llu/%llu"),
                    name, index, static_cast<uint64>(metadata.templates[index].gpuContainersJson.size()),
                    static_cast<uint64>(metadata.templates[index].gpuProgramsJson.size())));
            return false;
        }
        auto actor = world->SpawnActor<AActor>();
        auto sceneRoot = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(sceneRoot);
        sceneRoot->RegisterComponent();
        auto component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        // Effect axes and units = host's, so the effect basis is identity: an unconnected Draw Matrix
        // presents at the host world origin, and Owner Matrix presents at the owner transform itself.
        component->EffectAxes = FIntVector(1, 2, 3);
        component->HostUnitsPerMetre = 1;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        // One frame as in a running world: the shared effect world advances after the actor ticks,
        // and the staged GPU frame is issued and finishes.
        const auto step = [world, component](float delta)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            FlushRenderingCommands();
        };
        if (!TestEqual(FString::Printf(TEXT("%s starts through the public effect component"), name),
            component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(component->LastError);
            return false;
        }

        if (expectTemplateFluid)
        {
            TestTrue(TEXT("Spawnable template carries the fluid executable payload"),
                !metadata.templates.empty() && !metadata.templates[0].gpuProgramsJson.empty());
            TestTrue(TEXT("Single nested fixture has an authored root OnStart entry"),
                metadata.onStartNodeId.has_value());
        }
        // As over real frames: the shared effect world advances after the actor ticks, and the
        // staged GPU frame is issued and finishes.
        for (auto frame = 0; frame < 3; ++frame) step(0.03333334f);
        auto runtimes = FindGpuRuntimes(actor);
        auto fluidRuntimes = TArray<ULiberaGpuEffectRuntime*>{};
        auto particleRuntimes = TArray<ULiberaGpuEffectRuntime*>{};
        for (auto* runtime : runtimes)
        {
            (runtime->IsFluid2D() ? fluidRuntimes : particleRuntimes).Add(runtime);
        }
        TestTrue(FString::Printf(TEXT("%s creates at least one fluid runtime"), name),
            !fluidRuntimes.IsEmpty());
        TestEqual(FString::Printf(TEXT("%s preserves particle programs separately from fluids"), name),
            particleRuntimes.IsEmpty(), !expectParticle);
        if (expectParticle)
            TestTrue(TEXT("Mixed scope creates an actual particle runtime"),
                particleRuntimes.ContainsByPredicate([](const auto* runtime) { return !runtime->IsFluid2D(); }));
        if (FCString::Stricmp(name, TEXT("local-field-nested")) == 0)
        {
            TestEqual(TEXT("Local Field: the root and A each run their fluid"), fluidRuntimes.Num(), 2);
            TestEqual(TEXT("Local Field: B's particles started with both ancestor fields bound"), particleRuntimes.Num(), 1);
            TestEqual(TEXT("Local Field: the effect is still running"), component->LastResult, ELiberaRuntimeResult::Ok);
        }

        for (auto* runtime : fluidRuntimes)
        {
            auto pixels = TArray<FLinearColor>{};
            auto report = FString{};
            if (!TestTrue(TEXT("Compiler settings dispatch into real RGBA16F output"),
                runtime->VerifyFluid2DReadback(pixels, report)))
            {
                AddError(report);
                continue;
            }
            AddInfo(FString::Printf(TEXT("%s: %s"), name, *report));
            if (FCString::Stricmp(name, TEXT("odd-grid")) == 0)
            {
                TestEqual(TEXT("23x37 ceil-dispatch fixture returns exactly its non-square output cells"),
                    pixels.Num(), 23 * 37);
                TestFalse(TEXT("23x37 odd-dispatch output remains finite at all bounds"),
                    pixels.ContainsByPredicate([](const auto& pixel) {
                        return !FMath::IsFinite(pixel.R) || !FMath::IsFinite(pixel.G) ||
                            !FMath::IsFinite(pixel.B) || !FMath::IsFinite(pixel.A);
                    }));
                TestEqual(TEXT("Odd-grid settings preserve the authored 39 Jacobi iterations"),
                    runtime->VerifyFluid2DSettings(23, 37, 39), true);
            }
            auto colored = pixels.FindByPredicate([](const auto& pixel) { return pixel.A > 0.01f; });
            TestNotNull(TEXT("Compiled source emits nontransparent texels"), colored);
            if (colored)
            {
                TestTrue(TEXT("Fluid color channels survive adapter import and GPU execution"),
                    colored->R > colored->G * 2 && colored->G > colored->B * 1.5f);
            }
        }
        if (expectParticle && !particleRuntimes.IsEmpty())
        {
            auto report = FString{};
            TestTrue(TEXT("Mixed fixture retains actual GPU particle execution"),
                particleRuntimes[0]->VerifyGpuSmoke(report));
            AddInfo(report);
            if (FCString::Stricmp(name, TEXT("generated-output")) == 0)
            {
                TestTrue(TEXT("Generated DyeOutput is bound to the GPU particle program and samples (diagnostic raster)"),
                    particleRuntimes[0]->VerifyGeneratedTextureFramebuffer(report));
                AddInfo(report);
            }
        }
        if (expectTemplateFluid)
            TestTrue(TEXT("Nested template contains an actual independent fluid runtime"),
                fluidRuntimes.ContainsByPredicate([](const auto* runtime) { return runtime->IsFluid2D(); }));

        if (expectTemplateFluid && !fluidRuntimes.IsEmpty())
        {
            TestEqual(TEXT("Root OnStart automatically creates one child fluid instance"),
                component->GetGpuInstanceCount(), 1);
            step(1.8f); // 0.1 s already stepped: 1.9 s, before the two-second lifetime
            TestEqual(TEXT("Child fluid remains alive before its authored two-second lifetime"),
                component->GetGpuInstanceCount(), 1);
            step(0.2f);
            TestEqual(TEXT("Authored child lifetime retires only its nested fluid runtime"),
                component->GetGpuInstanceCount(), 0);
            TestTrue(TEXT("AutoDestroyWhenIdle=false keeps the root alive after child expiry"),
                component->bIsPlaying && !component->bRootFinished);
            step(0.03333334f);
            TestEqual(TEXT("Expired OnStart child is not respawned implicitly"),
                component->GetGpuInstanceCount(), 0);
        }
        else if (!fluidRuntimes.IsEmpty() && FCString::Stricmp(name, TEXT("generated-output")) != 0 &&
            FCString::Stricmp(name, TEXT("local-field-nested")) != 0)
        {
            step(0.25f);
            TestTrue(TEXT("AutoDestroyWhenIdle=false retains a live root fluid after idle time"),
                component->GetGpuInstanceCount() == runtimes.Num() &&
                component->bIsPlaying && !component->bRootFinished);
            const auto timeBeforePause = fluidRuntimes[0]->GetSimulationTime();
            component->Pause();
            actor->SetActorLocation(FVector(250, -125, 50));
            step(0.25f);
            FlushRenderingCommands();
            TestTrue(TEXT("Paused fluid holds simulation while public presentation tick remains active"),
                FMath::IsNearlyEqual(fluidRuntimes[0]->GetSimulationTime(), timeBeforePause));
            TestEqual(TEXT("Pause preserves all GPU scopes"), component->GetGpuInstanceCount(), runtimes.Num());
            // Unconnected Draw Matrix = identity (the effect basis, itself identity here), not the moved owner.
            auto presentation = FMatrix44f::Identity;
            if (FCString::Stricmp(name, TEXT("draw-matrix")) == 0)
            {
                presentation = FMatrix44f::Identity;
                presentation.M[0][3] = 25;
            }
            else if (FCString::Stricmp(name, TEXT("owner-matrix")) == 0)
            {
                presentation = FMatrix44f::Identity;
            }
            TestTrue(FString::Printf(TEXT("%s paused presentation preserves authored values or stays at identity"), name),
                fluidRuntimes[0]->VerifyFluid2DPresentation(presentation, true));
            actor->SetActorHiddenInGame(true);
            step(0);
            TestFalse(TEXT("Hidden owner suppresses the paused fluid presentation"),
                fluidRuntimes[0]->VerifyFluid2DPresentation(presentation, true));
            actor->SetActorHiddenInGame(false);
            step(0);
            TestTrue(TEXT("Restoring owner visibility restores the fluid presentation"),
                fluidRuntimes[0]->VerifyFluid2DPresentation(presentation, true));
            TestEqual(TEXT("Root fluid resumes through public Play"), component->Play(false), ELiberaRuntimeResult::Ok);
            if (FCString::Stricmp(name, TEXT("owner-matrix")) == 0)
            {
                TestEqual(TEXT("Host can update the compiled OwnerMatrix input"),
                    component->SetOwnerMatrix({1, 0, 0, 250, 0, 1, 0, -125,
                        0, 0, 1, 50, 0, 0, 0, 1}), ELiberaRuntimeResult::Ok);
                step(0.001f);
                presentation = FMatrix44f(
                    sceneRoot->GetComponentTransform().ToMatrixWithScale().GetTransposed());
                TestTrue(TEXT("Resumed OwnerMatrix applies the current owner transform exactly once"),
                    fluidRuntimes[0]->VerifyFluid2DPresentation(presentation, true));
            }
            TestEqual(TEXT("Natural end retires the root fluid scope"),
                component->RequestNaturalEnd(), ELiberaRuntimeResult::Ok);
            TestEqual(TEXT("No root fluid runtime survives authored natural end"),
                component->GetGpuInstanceCount(), 0);
        }
        component->Stop();
        TestEqual(TEXT("Stop retires all fluid and particle render states"),
            component->GetGpuInstanceCount(), 0);
        const auto restartResult = component->Play();
        if (!TestEqual(TEXT("Stopped package can reset cleanly"), restartResult, ELiberaRuntimeResult::Ok))
        {
            AddError(FString::Printf(TEXT("%s restart returned %d: %s"), name,
                static_cast<int32>(restartResult), *component->LastError));
        }
        step(0.03333334f);
        TestTrue(TEXT("Restart re-creates the authored active GPU/fluid scope"),
            component->GetGpuInstanceCount() > 0);
        component->Stop();
        component->DestroyComponent();
        return true;
    };

    auto success = runFixture(TEXT("fluid-only"), false, false);
    success &= runFixture(TEXT("mixed"), true, false);
    success &= runFixture(TEXT("nested"), false, true);
    success &= runFixture(TEXT("odd-grid"), false, false);
    success &= runFixture(TEXT("draw-matrix"), false, false);
    success &= runFixture(TEXT("owner-matrix"), false, false);
    success &= runFixture(TEXT("generated-output"), true, false);
    success &= runFixture(TEXT("generated-fields"), true, false);
    // Local Field: B (spawned by A, spawned by the root) reads the root's and A's fluids through its parent instances.
    success &= runFixture(TEXT("local-field-nested"), true, false);
    world->DestroyWorld(false);
    return success;
}

#endif
