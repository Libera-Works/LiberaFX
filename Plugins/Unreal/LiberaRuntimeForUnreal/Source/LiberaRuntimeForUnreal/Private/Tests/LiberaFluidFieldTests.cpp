#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuEffectAsset.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "Transport/LiberaQualityContext.h"

// Fluid Field (docs/design/field-kinds.md §7.1): an effect with a Fluid 2D tagged Libera.Ink and a Fluid 3D
// tagged Libera.Smoke, both read by its own Flow (Collect Libera Fluids). Each fluid reduces its coarse grid
// on the GPU and reads it back a few frames late. Fixtures: `CommentImageSmokeTests --world-field-fixtures
// <new dir>` (fluid-field.txt).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluidFieldTest, "Libera.Runtime.FluidField",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluidFieldTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory) || directory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid playback requires a real SM5 GPU."));
        return false;
    }
    auto lines = TArray<FString>{};
    auto parts = TArray<FString>{};
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Read fluid-field.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("fluid-field.txt")))) ||
        !TestEqual(TEXT("One fixture"), lines.Num(), 1) || (lines[0].ParseIntoArrayWS(parts), !TestEqual(TEXT("name, file, reader"), parts.Num(), 3)) ||
        !TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, parts[1]))))
        return false;
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    // #299: -LiberaFluidFieldRepeat=N plays the effect N times in one session (to reproduce a rare miss).
    auto repeat = 1;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidFieldRepeat="), repeat);
    auto rounds = 0;
    const auto round = [&]() -> bool
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(*FString::Printf(TEXT("LiberaFluidFieldWorld%d"), ++rounds)), nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        auto success = TestEqual(TEXT("Plays"), component->Play(), ELiberaRuntimeResult::Ok);
        if (!success) AddError(component->LastError);
        for (auto frame = 0; success && frame < 40; ++frame)
        {
            component->TickComponent(1.f / 30.f, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.f / 30.f);
            LiberaTestFrame::EndAndWaitForGpu();
        }
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        auto fluids = 0;
        for (auto* object : objects)
        {
            auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (!runtime || !runtime->HasRuntimeState() || !runtime->GetFluidField()) continue;
            ++fluids;
            const auto* kind = runtime->IsFluid3D() ? TEXT("Fluid 3D") : TEXT("Fluid 2D");
            AddInfo(FString::Printf(TEXT("%s (%s): %d grids read back, newest max speed %.3f m/s"), kind, *runtime->GetFluidField()->Tags[0],
                runtime->GetFluidFieldDeliveries(), runtime->GetLastFluidFieldSpeed()));
            if (runtime->GetFluidFieldDeliveries() == 0)
            {
                // #299: why no grid came: the fluid did not step, no Field collected it, or its readbacks never finished.
                uint32 given = 0, recorded = 0;
                runtime->ReadStepCountsForTest(given, recorded);
                auto readers = uint32{};
                auto grids = 0, pending = 0;
                runtime->ReadFluidFieldStateForTest(readers, grids, pending);
                AddError(FString::Printf(TEXT("%s: %u steps recorded, readers %u, %d grids made, %d readbacks in flight, quality stopped %d, "
                    "tier %d, playing %d, last error '%s' / '%s'"), kind, recorded, readers, grids, pending,
                    runtime->IsQualityStopped() ? 1 : 0, GetLiberaQualityTier(), runtime->bIsPlaying ? 1 : 0, *runtime->LastError,
                    *component->LastError));
            }
            TestTrue(FString::Printf(TEXT("%s grid arrives for Collect Libera Fluids"), kind), runtime->GetFluidFieldDeliveries() > 0);
            TestTrue(FString::Printf(TEXT("%s grid carries its flow"), kind), runtime->GetLastFluidFieldSpeed() > 1.e-3f);
        }
        TestEqual(TEXT("Both tagged fluids are Fluid Field sources"), fluids, 2);
        component->Stop();
        component->DestroyComponent();
        LiberaTestWorld::Destroy(world);
        return success;
    };
    for (auto index = 0; index < FMath::Max(1, repeat); ++index)
    {
        if (repeat > 1) AddInfo(FString::Printf(TEXT("round %d of %d"), index + 1, repeat));
        if (!round() || HasAnyErrors()) break;
    }
    return !HasAnyErrors();
}

// The texture of the fixtures' Flow Maps, found by its path like an asset of the project: 2 x 2 texels, the first row on top.
static TStrongObjectPtr<UTexture2D> LiberaFlowMapFixtureTexture()
{
    static auto kept = TWeakObjectPtr<UTexture2D>{}; // one name, and two tests that need it
    if (kept.IsValid()) return TStrongObjectPtr<UTexture2D>(kept.Get());
    auto* texture = UTexture2D::CreateTransient(2, 2, PF_A32B32G32R32F);
    if (!texture) return {};
    texture->Rename(TEXT("T_FlowMapFixture"), CreatePackage(TEXT("/Game/FX/T_FlowMapFixture")), REN_DontCreateRedirectors | REN_NonTransactional);
    auto& mip = texture->GetPlatformData()->Mips[0];
    const FLinearColor texels[] = {{.75f, .125f, 0}, {.25f, .125f, 0}, {.75f, .875f, 0}, {.25f, .875f, 0}};
    FMemory::Memcpy(mip.BulkData.Lock(LOCK_READ_WRITE), texels, sizeof(texels));
    mip.BulkData.Unlock();
    texture->UpdateResource();
    kept = texture;
    return TStrongObjectPtr<UTexture2D>(texture);
}

// #455 (docs/design/fluid-fields.md): GPU particles read a fluid by a copy on the GPU. Each fixture has a Fluid 2D and two systems of
// GPU particles, "Near" of the fluid's own effect and "Far" of an effect placed in it; each stands at (3, 0, 0) + the velocity that it
// reads, and a CPU particle at the origin sees how far away that is. In "gpu-only" nothing on the CPU reads the fluid, so no grid may
// come back; in "with-cpu" the particle Leaf reads the same place on the CPU; in "pushed"
// the fluid has no flow of its own, a Fluid 3D pushes it; in "flow-map" each effect has a Flow Map Field instead, and the
// particles stand at (3, 3, 0) + the first texel of its texture. Fixtures: `--world-field-fixtures` (gpu-fluid.txt).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFluidTest, "Libera.Runtime.GpuFluid",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFluidTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory) || directory.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid playback requires a real SM5 GPU."));
        return false;
    }
    auto lines = TArray<FString>{};
    if (!TestTrue(TEXT("Read gpu-fluid.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("gpu-fluid.txt")))) ||
        !TestEqual(TEXT("Five fixtures"), lines.Num(), 5))
        return false;
    const auto keep = LiberaFlowMapFixtureTexture();
    if (!TestTrue(TEXT("The Flow Map texture"), keep.IsValid())) return false;
    struct FSeen
    {
        double Near = 0, Far = 0;
        FVector Leaf = FVector::ZeroVector;
        int32 Deliveries = 0;
    };
    const auto read = [&](const AActor* actor, const FString& id, FVector4& out)
    {
        auto* playback = actor->FindComponentByClass<ULiberaSpawnableComponent>();
        if (!TestNotNull(TEXT("The effect's playback"), playback)) return false;
        auto system = FGuid{};
        auto count = uint32{};
        auto particle = uint64{};
        double x, y, z, sx, sy;
        return TestTrue(TEXT("System id parses"), FGuid::Parse(id, system)) &&
            TestEqual(TEXT("Read the count"), playback->ReadCpuParticleCount(system, count), ELiberaRuntimeResult::Ok) &&
            TestTrue(TEXT("The system has a particle"), count > 0) &&
            TestEqual(TEXT("Read the particle"), playback->ReadCpuParticleAt(system, 0, particle, x, y, z, out.X, out.Y, out.Z, out.W, sx, sy),
                ELiberaRuntimeResult::Ok);
    };
    const auto play = [&](ULiberaSpawnableAsset* asset, const TArray<FString>& parts, const FQuat& turn, FSeen& seen)
    {
        static auto rounds = 0;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(*FString::Printf(TEXT("LiberaGpuFluidWorld%d"), ++rounds)), nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorRotation(turn);
        auto* component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        auto success = TestEqual(TEXT("Plays"), component->Play(), ELiberaRuntimeResult::Ok);
        for (auto frame = 0; success && frame < 150; ++frame)
        {
            component->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.f / 60.f);
            LiberaTestFrame::EndAndWaitForGpu();
        }
        success = TestTrue(FString::Printf(TEXT("No error (%s)"), *component->LastError), component->LastError.IsEmpty()) && success;
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        auto grids = 0;
        for (auto* object : objects)
        {
            auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (!runtime || !runtime->HasRuntimeState() || !runtime->GetFluidField()) continue;
            auto readers = uint32{};
            auto pending = 0;
            runtime->ReadFluidFieldStateForTest(readers, grids, pending);
            seen.Deliveries += runtime->GetFluidFieldDeliveries();
        }
        auto own = FVector4{}, other = FVector4{}, leaf = FVector4{};
        success = success && TestTrue(TEXT("The fluid makes its grid on the GPU"), grids > 0) &&
            read(actor, parts[2], own) && read(actor, parts[3], other) && (parts.Num() < 7 || read(actor, parts[6], leaf)) &&
            TestEqual(TEXT("The particles of the own effect are seen"), own.W, 1.0) &&
            TestEqual(TEXT("The particles of the other effect are seen"), other.W, 1.0);
        seen.Near = own.Z;
        seen.Far = other.Z;
        seen.Leaf = FVector(leaf.X, leaf.Y, leaf.Z);
        component->Stop();
        component->DestroyComponent();
        LiberaTestWorld::Destroy(world);
        return success;
    };
    for (const auto& line : lines)
    {
        auto parts = TArray<FString>{};
        auto bytes = TArray<uint8>{};
        line.ParseIntoArrayWS(parts);
        if (!TestTrue(TEXT("name, file, Near, Far, two GPU systems"), parts.Num() >= 6) ||
            !TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, parts[1]))))
            return false;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto upright = FSeen{}, turned = FSeen{};
        // Turned about an axis that is none of the fluid's: the particles see the same, if the velocity turns too.
        if (parts[0] == TEXT("flow-map"))
        {
            // It lies in the space of the effect and does not follow the owner. (3, 3) + (.5, -.75).
            if (!play(asset, parts, FQuat::Identity, upright)) return false;
            AddInfo(FString::Printf(TEXT("flow-map: %f %f"), upright.Near, upright.Far));
            const auto expected = FVector2D(3.5, 2.25).Size();
            TestEqual(TEXT("The particles read the first texel of the Flow Map"), upright.Near, expected, 0.02);
            TestEqual(TEXT("The placed effect reads its own Flow Map"), upright.Far, expected, 0.02);
            TestEqual(TEXT("Nothing is read back when only the GPU reads"), upright.Deliveries, 0);
            continue;
        }
        if (!play(asset, parts, FQuat::Identity, upright) || !play(asset, parts, FQuat(FVector(1, 2, 3).GetSafeNormal(), 1.1), turned)) return false;
        AddInfo(FString::Printf(TEXT("%s: upright %f %f, turned %f %f, %d grids read back"), *parts[0], upright.Near, upright.Far, turned.Near,
            turned.Far, upright.Deliveries));
        TestTrue(TEXT("The GPU particles read a flow"), FMath::Abs(upright.Near - 3) > 0.05);
        TestEqual(TEXT("The reader of the other effect reads the same"), upright.Far, upright.Near, 0.02);
        TestEqual(TEXT("The flow turns with the fluid"), turned.Near, upright.Near, 0.02);
        TestEqual(TEXT("And for the other effect"), turned.Far, upright.Near, 0.02);
        if (parts.Num() < 7) TestEqual(TEXT("Nothing is read back when only the GPU reads"), upright.Deliveries + turned.Deliveries, 0);
        else
        {
            TestTrue(TEXT("The fluid is read back for the CPU reader"), upright.Deliveries > 0);
            TestEqual(TEXT("GPU and CPU read the same flow"), upright.Near, (FVector(3, 0, 0) + upright.Leaf).Size(), 0.02);
        }
    }
    return !HasAnyErrors();
}

// #455 (docs/design/fluid-fields.md): a Flow Map is a fluid that stands still, made once for each of its readers. In "flow-map-many"
// one Spawnable Group is started 20 times at once and each instance has its own Flow Map; it plays a second time with every first
// read-back lost, which is made again. In "flow-map-again" the only reader is a group that ends after 1.5 s and starts again after
// 3 s: it reads the second time too. Same expectations as Godot's flow_map_smoke and Unity's LiberaFlowMapVerification.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFlowMapTest, "Libera.Runtime.FlowMap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFlowMapTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory) || directory.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid playback requires a real SM5 GPU."));
        return false;
    }
    const auto keep = LiberaFlowMapFixtureTexture();
    if (!TestTrue(TEXT("The Flow Map texture"), keep.IsValid())) return false;
    auto worlds = 0;
    const auto play = [&](const TCHAR* name, int32 frames, int32 lose, int32 fields, int32 deliveries)
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return;
#if WITH_EDITOR // only the editor lists the keys
        // The inspector lists the texture, takes another one for it, and a cook finds it (as Core's resourceKeys does).
        auto keys = TArray<FLiberaPackageResourceOverride>{};
        auto error = FString{};
        TestTrue(TEXT("Read the engine resources"), asset->GetPackageResourceKeys(keys, error));
        TestTrue(TEXT("The Flow Map's texture is an engine resource of the package"), keys.ContainsByPredicate([](const auto& key)
            { return key.Kind == ELiberaPackageResourceKind::Texture && key.Identity == TEXT("/Game/FX/T_FlowMapFixture.T_FlowMapFixture"); }));
#endif
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(*FString::Printf(TEXT("LiberaFlowMapWorld%d"), ++worlds)), nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated world"), world)) return;
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        ULiberaGpuEffectRuntime::LoseFluidReadbacksForTest(lose);
        TestEqual(TEXT("Plays"), component->Play(), ELiberaRuntimeResult::Ok);
        for (auto frame = 0; frame < frames; ++frame)
        {
            component->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.f / 60.f);
            LiberaTestFrame::EndAndWaitForGpu();
        }
        ULiberaGpuEffectRuntime::LoseFluidReadbacksForTest(0);
        TestTrue(FString::Printf(TEXT("%s has no error (%s)"), name, *component->LastError), component->LastError.IsEmpty());
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects);
        auto seen = 0;
        for (auto* object : objects)
        {
            const auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
            if (!runtime || !runtime->HasRuntimeState() || !runtime->GetFluidField()) continue;
            ++seen;
            TestEqual(FString::Printf(TEXT("%s, %d lost: each reader gets the map once"), name, lose), runtime->GetFluidFieldDeliveries(), deliveries);
        }
        TestEqual(FString::Printf(TEXT("%s: every group has its Flow Map"), name), seen, fields);
        component->Stop();
        component->DestroyComponent();
        LiberaTestWorld::Destroy(world);
    };
    play(TEXT("flow-map-many"), 60, 0, 20, 1);
    play(TEXT("flow-map-many"), 60, 20, 20, 1);
    play(TEXT("flow-map-again"), 210, 0, 1, 2);
    return !HasAnyErrors();
}

// #391: a fluid that was off begins anew, so nobody on the CPU may get what it was before. "fluid-stop-grid.lfxp" is the effect of
// Libera.Runtime.FluidField, "fluid-stop-points.lfxp" a Fluid 3D whose dense cells World Fields collect; in both the fluids are off on Low.
// What a step makes on the GPU can reach the CPU two ticks later at the earliest: the next step finds the read-back, and the tick after
// it takes it. So nothing may come in the first two ticks after the fluid is on again. "particles-stop-points.lfxp" and
// "particles-stop-grid.lfxp" (#549) are the same for GPU particles that World Fields collect and that a Particle Field gathers; they are
// born once, so the CPU may read nothing of them from the moment they are off. "particles-stop-sets.lfxp" is the same for
// the Point Sets that they publish. Fixtures: `--world-field-fixtures`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFluidOffAndOnTest, "Libera.Runtime.FluidOffAndOn",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaFluidOffAndOnTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory) || directory.IsEmpty())
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid playback requires a real SM5 GPU."));
        return false;
    }
    const auto previousTier = GetLiberaQualityTier();
    auto worlds = 0;
    enum class ERead { FluidGrid, Points, ParticleGrid };
    UWorld* world = nullptr;
    AActor* actor = nullptr;
    ULiberaEffectComponent* component = nullptr;
    const auto tick = [&](int32 tier, int32 frames, float delta = 1.f / 30.f)
    {
        SetLiberaQualityTier(tier);
        for (auto frame = 0; frame < frames; ++frame)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            LiberaTestFrame::EndAndWaitForGpu();
        }
    };
    const auto start = [&](const TCHAR* name, int32 tier = 2)
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return false;
        auto* asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
            .ShouldSimulatePhysics(false).SetTransactional(false);
        world = UWorld::CreateWorld(EWorldType::Game, false, FName(*FString::Printf(TEXT("LiberaFluidOffWorld%d"), ++worlds)), nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        SetLiberaQualityTier(tier);
        return TestEqual(TEXT("Plays"), component->Play(), ELiberaRuntimeResult::Ok);
    };
    const auto stop = [&](const TCHAR* name)
    {
        TestTrue(FString::Printf(TEXT("%s has no error (%s)"), name, *component->LastError), component->LastError.IsEmpty());
        component->Stop();
        component->DestroyComponent();
        LiberaTestWorld::Destroy(world);
    };
    const auto readerOf = [&](const TCHAR* name, FGuid& system)
    {
        auto id = FString{};
        return TestTrue(TEXT("Read the id"), FFileHelper::LoadFileToString(id, *FPaths::Combine(directory, FString(name) + TEXT(".txt")))) &&
            TestTrue(TEXT("The id parses"), FGuid::Parse(id.TrimStartAndEnd(), system));
    };
    // The colour of the first particle of a CPU system.
    const auto read = [&](const FGuid& system, FVector4& color)
    {
        auto* playback = actor->FindComponentByClass<ULiberaSpawnableComponent>();
        auto particle = uint64{};
        double x, y, z, sx, sy;
        return TestNotNull(TEXT("The effect's playback"), playback) && TestEqual(TEXT("Read the particle"),
            playback->ReadCpuParticleAt(system, 0, particle, x, y, z, color.X, color.Y, color.Z, color.W, sx, sy), ELiberaRuntimeResult::Ok);
    };
    // without: what the CPU particle of <name>.txt reads when there are no GPU particles; more while they are on.
    const auto play = [&](const TCHAR* name, ERead what, double without = -1)
    {
        if (!start(name)) return;
        auto system = FGuid{};
        if (without >= 0 && !readerOf(name, system)) return;
        const auto seen = [&](bool on, const TCHAR* when)
        {
            auto color = FVector4{};
            if (without < 0 || !read(system, color)) return;
            TestTrue(FString::Printf(TEXT("%s, %s: the CPU reads %f"), name, when, color.W), on ? color.W > without + .01 : color.W == without);
        };
        tick(2, 60);
        seen(true, TEXT("on"));
        auto fluids = TArray<ULiberaGpuEffectRuntime*>{};
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() &&
                (what == ERead::Points ? runtime->GetFieldSource() != nullptr : what == ERead::ParticleGrid ? runtime->GetParticleFieldCount() > 0 :
                    runtime->GetFluidField() != nullptr)) fluids.Add(runtime);
        TestEqual(FString::Printf(TEXT("%s: the fluids that are read"), name), fluids.Num(), what == ERead::FluidGrid ? 2 : 1);
        const auto delivered = [&](const ULiberaGpuEffectRuntime* fluid) 
        {
            return what == ERead::Points ? fluid->GetFieldPointDeliveries() : what == ERead::ParticleGrid ? fluid->GetParticleFieldDeliveries() :
                fluid->GetFluidFieldDeliveries();
        };
        // While no time passes, a fluid asks for nothing: only what was on its way arrives.
        const auto all = [&]
        {
            auto numbers = TArray<int32>{};
            for (const auto* fluid : fluids) numbers.Add(delivered(fluid));
            return numbers;
        };
        if (what == ERead::FluidGrid || (what == ERead::Points && without < 0))
        {
            tick(2, 5, 0);
            const auto paused = all();
            tick(2, 10, 0);
            const auto after = all();
            for (auto index = 0; index < fluids.Num(); ++index)
                TestEqual(FString::Printf(TEXT("%s, fluid %d: nothing is read back while the effect is paused"), name, index), after[index], paused[index]);
            tick(2, 10);
            const auto again = all();
            for (auto index = 0; index < fluids.Num(); ++index)
                TestTrue(FString::Printf(TEXT("%s, fluid %d: it goes on after the pause"), name, index), again[index] > after[index]);
        }
        auto played = TArray<int32>{}, off = TArray<int32>{};
        for (const auto* fluid : fluids) played.Add(delivered(fluid));
        tick(0, 5);
        seen(false, TEXT("off"));
        for (const auto* fluid : fluids)
        {
            TestTrue(TEXT("The fluid is off on Low"), fluid->IsQualityStopped());
            off.Add(delivered(fluid));
        }
        tick(2, 1);
        seen(false, TEXT("the first tick after"));
        tick(2, 1);
        seen(false, TEXT("the second tick after"));
        for (auto index = 0; index < fluids.Num(); ++index)
        {
            const auto early = delivered(fluids[index]) - off[index];
            AddInfo(FString::Printf(TEXT("%s, fluid %d: %d deliveries while on, %d while off, %d in the first two ticks after"), name, index,
                played[index], off[index] - played[index], early));
            TestTrue(TEXT("It is read back while it is on"), played[index] > 0);
            TestEqual(FString::Printf(TEXT("%s, fluid %d: nothing of what it was before comes back"), name, index), early, 0);
        }
        tick(2, 1);
        seen(false, TEXT("the third tick after"));
        tick(2, 60);
        seen(false, TEXT("long after")); // none is born again
        for (auto index = 0; index < fluids.Num(); ++index)
            if (what == ERead::Points && without >= 0) // only a read-back with points in it is counted, and none is born again
                TestEqual(FString::Printf(TEXT("%s: no points after that"), name), delivered(fluids[index]), off[index]);
            else TestTrue(TEXT("Then it is read back again"), delivered(fluids[index]) > off[index]);
        stop(name);
    };
    // A fluid that is born between two frames steps the rest of its first frame, not all of it.
    const auto late = [&]
    {
        const auto* name = TEXT("fluid-late");
        if (!start(name)) return;
        tick(2, 20, 1.f / 60.f);
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects);
        auto fluids = 0;
        for (auto* object : objects)
        {
            auto* runtime = Cast<ULiberaGpuEffectRuntime>(object);
            const auto seconds = runtime && runtime->HasRuntimeState() ? runtime->ReadFluidTimeForTest() : -1;
            if (seconds < 0) continue;
            ++fluids;
            TestNearlyEqual(TEXT("A late fluid simulates from its birth on"), seconds, 20. / 60 - .108, .001);
        }
        TestEqual(TEXT("Both late fluids play"), fluids, 2);
        stop(name);
    };
    // #574: Inside in the first steps, before any grid came back, and on Low without one: 1 in each fluid, 0 at the origin. The first
    // step takes no time.
    const auto placed = [&](int32 tier)
    {
        const auto* name = TEXT("fluid-placed");
        auto text = FString{};
        if (!TestTrue(TEXT("Read the ids"), FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, TEXT("fluid-placed.txt")))) || !start(name, tier)) return;
        auto ids = TArray<FString>{};
        text.TrimStartAndEnd().ParseIntoArray(ids, TEXT(" "));
        TestEqual(TEXT("fluid-placed.txt names three readers"), ids.Num(), 3);
        tick(tier, 1, 0);
        for (auto step = 1; step <= 5; ++step)
        {
            tick(tier, 1);
            for (auto index = 0; index < ids.Num(); ++index)
            {
                auto system = FGuid{};
                auto color = FVector4{};
                if (!TestTrue(TEXT("The id parses"), FGuid::Parse(ids[index], system)) || !read(system, color)) continue;
                TestEqual(FString::Printf(TEXT("%s, tier %d, step %d: inside at reader %d (the flat fluid, the volume, the origin)"), name, tier, step, index),
                    color.W, index < 2 ? 1. : 0.);
            }
        }
        stop(name);
    };
    // #590: a Fluid 3D with the size of its owner, which grows from scale 0, shrinks to 0 and grows again. The effect goes on, and so does the fluid.
    const auto growing = [&]
    {
        const auto* name = TEXT("fluid-growing");
        auto system = FGuid{};
        if (!readerOf(name, system) || !start(name)) return;
        for (auto step = 1; step <= 93; ++step)
        {
            // 0 until 0.25 s, 1 around 0.5 s, 0 from 0.75 to 1.25 s, 1 around 1.5 s.
            actor->SetActorScale3D(FVector(FMath::Clamp(-4. * FMath::Cos(2. * UE_DOUBLE_PI * step / 60.), 0., 1.)));
            tick(2, 1, 1.f / 60.f);
            if (step != 12 && step != 33 && step != 63 && step != 93) continue; // 0.2, 0.55, 1.05 and 1.55 s
            auto color = FVector4{};
            if (!read(system, color)) break;
            TestEqual(FString::Printf(TEXT("A Field finds the fluid only while it has a volume (step %d)"), step), color.W, step == 33 || step == 93 ? 1. : 0.);
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects);
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && runtime->GetFluidField())
                    TestNearlyEqual(FString::Printf(TEXT("The fluid is simulated on while it has none (step %d)"), step), runtime->ReadFluidTimeForTest(), step / 60., .001);
        }
        stop(name);
    };
    // The points, the lines and the events that GPU particles publish as Point Sets, as a particle of the CPU and one of the GPU count them: 16 of
    // each while they are on, none from the moment they are off (the CPU: one frame later).
    const auto sets = [&](int32 frames)
    {
        const auto* name = TEXT("particles-stop-sets");
        auto system = FGuid{};
        if (!readerOf(name, system) || !start(name)) return;
        ULiberaGpuEffectRuntime* watch = nullptr;
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && runtime->GetPointSetPublishCount() == 0) watch = runtime;
        const auto counts = [&](int32 tier)
        {
            tick(tier, 1);
            auto cpu = FVector4{};
            auto bytes = TArray<uint8>{};
            auto report = FString{};
            if (!watch || !read(system, cpu) || !watch->ReadParticlesForTest(1, bytes, report)) return FString(TEXT("not read: ")) + report;
            const auto gpu = liberafx::gpu::readGpuParticle(bytes.GetData(), 0);
            return FString::Printf(TEXT("%.0f %.0f %.0f / %.0f %.0f %.0f"), cpu.X, cpu.Y, cpu.Z, gpu.color[0], gpu.color[1], gpu.color[2]);
        };
        tick(2, 30);
        const auto before = counts(2);
        auto off = TArray<FString>{}, on = TArray<FString>{};
        for (auto frame = 0; frame < frames; ++frame) off.Add(counts(0));
        for (auto frame = 0; frame < 20; ++frame) on.Add(counts(2));
        AddInfo(FString::Printf(TEXT("%s, the points, lines and events of the CPU / the GPU: on %s; off %s; on again %s"), name, *before,
            *FString::Join(off, TEXT(", ")), *FString::Join(on, TEXT(", "))));
        TestEqual(TEXT("All are read while they are on"), before, FString(TEXT("16 16 16 / 16 16 16")));
        TestTrue(FString::Printf(TEXT("The GPU counts none at once: %s"), *off[0]), off[0].EndsWith(TEXT("/ 0 0 0")));
        off.RemoveAt(0);
        off.Append(on);
        for (const auto& value : off)
            if (value != TEXT("0 0 0 / 0 0 0"))
            {
                AddError(FString::Printf(TEXT("%s: something of what it was before is read after it was off, %d frames: %s"), name, frames, *value));
                break;
            }
        stop(name);
    };
    late();
    placed(2);
    placed(0);
    growing();
    play(TEXT("fluid-stop-grid"), ERead::FluidGrid);
    play(TEXT("fluid-stop-points"), ERead::Points);
    // #549: GPU particles. The Crystal counts itself and their one point; the other reads a Particle Field of them.
    play(TEXT("particles-stop-points"), ERead::Points, 1);
    play(TEXT("particles-stop-grid"), ERead::ParticleGrid, 0);
    sets(1);
    sets(10);
    SetLiberaQualityTier(previousTier);
    return !HasAnyErrors();
}
#endif
