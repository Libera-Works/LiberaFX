#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/UObjectHash.h"

// Fluid 3D (docs/design/fluid-3d.md) through the public effect component: the compiler's
// Fluid3D samples (LiberaFx.Tests --particle-sample-fixtures <dir>) are
// played on a real SM5 GPU and their Published buffers, volume pixels, particles and World
// Field readback are checked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableFluid3DSamplesTest,
    "Libera.Runtime.Spawnable.Fluid3DSamples",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FFluid3DTotals
{
    double Density = 0;
    double DensityLift = 0;
    double Temperature = 0;
    double MaxTemperature = 0;
    double Smoke = 0;
    double Water = 0;
    double WaterHeight = 0;
    double MaxSpeed = 0;
};

FFluid3DTotals SumFluid3D(const TArray<FVector4f>& published, const FIntVector& grid)
{
    auto totals = FFluid3DTotals{};
    const auto cells = grid.X * grid.Y * grid.Z;
    for (auto index = 0; index < cells; ++index)
    {
        const auto& motion = published[index];
        const auto& heat = published[cells + index];
        const auto y = (index / grid.X) % grid.Y;
        totals.Density += motion.W;
        totals.DensityLift += motion.W * motion.Y;
        totals.Temperature += heat.X;
        totals.MaxTemperature = FMath::Max(totals.MaxTemperature, double(heat.X));
        totals.Smoke += heat.Y;
        totals.Water += heat.Z;
        totals.WaterHeight += heat.Z * (y + 0.5);
        totals.MaxSpeed = FMath::Max(totals.MaxSpeed, double(FVector3f(motion).Size()));
    }
    return totals;
}

// A lit Fluid 3D (docs/design/fluid-3d-light.md, #349): the bright side follows the level's brightest directional light, or the
// one that Fluid Light names, also while the effect stands still.
bool FluidFollowsTheLight(FAutomationTestBase& test, UWorld& world, const FString& directory)
{
    auto bytes = TArray<uint8>{};
    if (!test.TestTrue(TEXT("Fluid3DThickSmoke reads"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("Fluid3DThickSmoke.lfxp")))))
        return false;
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!test.TestEqual(TEXT("Fluid3DThickSmoke validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    // The picture's camera looks along +X and +Y: +Y is on its right.
    const auto turn = [](ADirectionalLight* light, double side) { light->GetLightComponent()->SetWorldRotation(FVector(0, -side, -0.45).Rotation()); };
    const auto newSun = [&](float brightness)
    {
        auto* light = world.SpawnActor<ADirectionalLight>();
        light->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        light->GetLightComponent()->SetIntensity(brightness * UE_PI); // shows `brightness` on a white matte surface
        light->GetLightComponent()->SetLightColor(FLinearColor::White);
        turn(light, 1);
        return light;
    };
    auto* sun = newSun(0.8f);
    auto* weaker = newSun(0.4f);
    auto* actor = world.SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    auto success = test.TestEqual(TEXT("Fluid3DThickSmoke plays"), component->Play(), ELiberaRuntimeResult::Ok);
    const auto step = [&](float delta)
    {
        ++GFrameCounter; // the level's light is taken once per frame
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(&world, LEVELTICK_All, delta);
        LiberaTestFrame::EndAndWaitForGpu();
    };
    for (auto frame = 0; success && frame < 50; ++frame) step(1.f / 60.f);
    const auto halves = [&](const TCHAR* name)
    {
        step(0);
        auto result = FVector2D::ZeroVector;
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && runtime->IsFluid3D())
            {
                auto covered = 0;
                auto orthographic = 1.0f;
                auto report = FString{};
                success &= test.TestTrue(TEXT("The lit volume draws"), runtime->VerifyFluid3DFramebuffer(covered, orthographic, report, &result, name));
            }
        test.AddInfo(FString::Printf(TEXT("Lit Fluid 3D, %s: left and right half %.1f %.1f"), name, result.X, result.Y));
        return result;
    };
    const auto side = [](const FVector2D& value) { return value.Y / FMath::Max(value.X, 1.e-3); };
    const auto right = halves(TEXT("light from the right"));
    turn(sun, -1);
    const auto left = halves(TEXT("light from the left"));
    component->FluidLight = weaker;
    const auto named = halves(TEXT("the weaker light, from the right, is named"));
    component->FluidLight = nullptr;
    sun->GetLightComponent()->SetVisibility(false);
    weaker->GetLightComponent()->SetVisibility(false);
    const auto dark = halves(TEXT("no light"));
    success &= test.TestTrue(TEXT("The bright side of the smoke follows the light"), side(right) > 1.3 * side(left));
    success &= test.TestTrue(TEXT("Fluid Light names the light on the smoke"), side(named) > 1.3 * side(left) && named.Y < 0.8 * right.Y);
    success &= test.TestTrue(TEXT("Without a directional light only the fluid's own light from all around is left"),
        dark.X + dark.Y > 0.1 && dark.X + dark.Y < 0.7 * (left.X + left.Y));
    component->Stop();
    component->DestroyComponent();
    world.DestroyActor(sun);
    world.DestroyActor(weaker);
    return success;
}
}

bool FLiberaSpawnableFluid3DSamplesTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluid3DSamples="), directory) || directory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluid3DSamples"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid3D playback requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSpawnableFluid3DWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated Fluid3D world"), world)) return false;

    auto runSample = [this, world, &directory](const TCHAR* name)
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(FString::Printf(TEXT("%s sample reads"), name),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return false;
        auto asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString::Printf(TEXT("%s package validates"), name), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        auto actor = world->SpawnActor<AActor>();
        auto root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto component = NewObject<ULiberaEffectComponent>(actor);
        component->bAutoPlay = false;
        component->Package = asset;
        actor->AddInstanceComponent(component);
        component->RegisterComponent();
        if (!TestEqual(FString::Printf(TEXT("%s plays"), name), component->Play(), ELiberaRuntimeResult::Ok))
        {
            AddError(component->LastError);
            component->DestroyComponent();
            return false;
        }
        // One frame as in a running world: the shared effect world advances after the actor ticks,
        // and queued GPU work finishes (readbacks are polled a few steps late, never awaited).
        const auto step = [world, component](float delta)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            LiberaTestFrame::EndAndWaitForGpu();
        };
        const auto findRuntimes = [actor](TArray<ULiberaGpuEffectRuntime*>& volumes, TArray<ULiberaGpuEffectRuntime*>& particles)
        {
            volumes.Reset();
            particles.Reset();
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
                    (runtime->IsFluid3D() ? volumes : particles).Add(runtime);
        };
        auto volumes = TArray<ULiberaGpuEffectRuntime*>{};
        auto particles = TArray<ULiberaGpuEffectRuntime*>{};
        step(0);
        findRuntimes(volumes, particles);
        if (!TestEqual(FString::Printf(TEXT("%s runs one Fluid 3D"), name), volumes.Num(), 1))
        {
            component->Stop();
            component->DestroyComponent();
            return false;
        }
        auto published = TArray<FVector4f>{};
        auto grid = FIntVector{};
        auto report = FString{};
        auto before = FFluid3DTotals{};
        if (TestTrue(FString::Printf(TEXT("%s initial Published readback"), name), volumes[0]->ReadFluid3DForTest(published, grid, report)))
            before = SumFluid3D(published, grid);
        else AddError(report);
        for (auto frame = 0; frame < 66; ++frame)
        {
            step(1.f / 30.f);
            findRuntimes(volumes, particles);
            if (volumes.IsEmpty())
            {
                AddError(FString::Printf(TEXT("%s lost its volume at frame %d: playing=%d rootFinished=%d gpu=%d result=%d error=%s"),
                    name, frame, component->IsPlaying(), component->GetState() == ELiberaEffectState::Finished, component->GetGpuInstanceCount(),
                    int32(component->LastResult), *component->LastError));
                break;
            }
        }
        findRuntimes(volumes, particles);
        if (!TestEqual(FString::Printf(TEXT("%s keeps its Fluid 3D"), name), volumes.Num(), 1))
        {
            AddError(FString::Printf(TEXT("%s: %s"), name, *component->LastError));
            component->Stop();
            component->DestroyComponent();
            return false;
        }
        auto after = FFluid3DTotals{};
        if (!TestTrue(FString::Printf(TEXT("%s Published readback after 2 s"), name), volumes[0]->ReadFluid3DForTest(published, grid, report)))
        {
            AddError(report);
            component->Stop();
            component->DestroyComponent();
            return false;
        }
        after = SumFluid3D(published, grid);
        AddInfo(FString::Printf(TEXT("%s %dx%dx%d: density %.3f (lift %.3f), temperature %.3f (max %.3f), smoke %.3f, water %.3f -> %.3f (height %.3f -> %.3f), max speed %.3f"),
            name, grid.X, grid.Y, grid.Z, after.Density, after.DensityLift, after.Temperature, after.MaxTemperature,
            after.Smoke, before.Water, after.Water,
            before.Water > 0 ? before.WaterHeight / before.Water : 0.0, after.Water > 0 ? after.WaterHeight / after.Water : 0.0,
            after.MaxSpeed));
        TestTrue(FString::Printf(TEXT("%s velocity moves"), name), after.MaxSpeed > 1.e-3);

        const auto is = [name](const TCHAR* sample) { return FCString::Strcmp(name, sample) == 0; };
        if (is(TEXT("Fluid3DSmoke")) || is(TEXT("Fluid3DParticles")) || is(TEXT("Fluid3DWorldField")) || is(TEXT("FieldFluidCarry")))
        {
            TestTrue(FString::Printf(TEXT("%s source injects density"), name), after.Density > 1.e-3);
            if (is(TEXT("Fluid3DSmoke")))
                TestTrue(TEXT("Buoyant smoke rises (density-weighted velocity is up)"), after.DensityLift > 0);
        }
        if (is(TEXT("Fluid3DFire")))
        {
            TestTrue(TEXT("Burning fuel heats the volume"), after.MaxTemperature > 1.e-2);
            TestTrue(TEXT("Burning fuel makes smoke"), after.Smoke > 1.e-3);
        }
        if (is(TEXT("Fluid3DWater")))
        {
            TestTrue(TEXT("The water box starts with water"), before.Water > 1);
            // The fraction is advected semi-Lagrangian: not exact, but the volume must stay near its start.
            TestTrue(TEXT("Water volume stays within 30% after 2 s"),
                before.Water > 0 && FMath::Abs(after.Water - before.Water) <= before.Water * 0.3);
            TestTrue(TEXT("Water does not climb (its centre of mass is not higher)"),
                after.WaterHeight / FMath::Max(after.Water, 1.e-6) <= before.WaterHeight / FMath::Max(before.Water, 1.e-6) + 0.5);
        }
        if (is(TEXT("Fluid3DParticles")) || is(TEXT("Fluid3DWorldField")))
        {
            if (TestTrue(FString::Printf(TEXT("%s runs GPU particles beside the volume"), name), !particles.IsEmpty()))
            {
                auto particleBytes = TArray<uint8>{};
                if (TestTrue(TEXT("GPU particle readback"), particles[0]->ReadParticlesForTest(256, particleBytes, report)))
                {
                    auto alive = 0;
                    auto moving = 0;
                    auto finite = true;
                    for (auto index = 0; index < static_cast<int32>(liberafx::gpu::gpuParticleCount(particleBytes.Num())); ++index)
                    {
                        const auto particle = liberafx::gpu::readGpuParticle(particleBytes.GetData(), index);
                        if (!particle.alive) continue;
                        ++alive;
                        for (auto lane = 0; lane < 3; ++lane) finite &= FMath::IsFinite(particle.position[lane]) && FMath::IsFinite(particle.velocity[lane]);
                        finite &= FMath::IsFinite(particle.age) && FMath::IsFinite(particle.lifetime);
                        if (FVector3f(particle.velocity[0], particle.velocity[1], particle.velocity[2]).Size() > 1.e-3f) ++moving;
                        if (alive == 1) AddInfo(FString::Printf(TEXT("%s first particle at (%.3f, %.3f, %.3f)"), name, particle.position[0], particle.position[1], particle.position[2]));
                    }
                    AddInfo(FString::Printf(TEXT("%s particles: alive %d, moving %d"), name, alive, moving));
                    TestTrue(TEXT("Particles stay finite"), finite);
                    TestTrue(TEXT("Some particles are alive"), alive > 0);
                    TestTrue(is(TEXT("Fluid3DParticles")) ? TEXT("Particles move with the sampled volume velocity")
                        : TEXT("Seekers accelerate towards the published smoke (Smoke:force)"), moving > 0);
                }
                else AddError(report);
            }
        }
        if (is(TEXT("Fluid3DWorldField")))
        {
            const auto& points = volumes[0]->GetLastFieldPoints();
            AddInfo(FString::Printf(TEXT("World Field readback: %d deliveries, newest %d points, first (%.3f, %.3f, %.3f)"),
                volumes[0]->GetFieldPointDeliveries(), volumes[0]->GetLastFieldPointCount(),
                points.Num() >= 3 ? points[0] : 0.0, points.Num() >= 3 ? points[1] : 0.0, points.Num() >= 3 ? points[2] : 0.0));
            TestTrue(TEXT("Dense smoke cells arrive as World Field points (Libera.Smoke)"), volumes[0]->GetFieldPointDeliveries() > 0);
        }
        else
        {
            TestEqual(FString::Printf(TEXT("%s without a Collect Libera Particles never reads points back"), name),
                volumes[0]->GetFieldPointDeliveries(), 0);
        }
        // Fluid Field (field-kinds.md §7.1): Wind collects the smoke, so its coarse grid is read back.
        if (is(TEXT("FieldFluidCarry")))
        {
            AddInfo(FString::Printf(TEXT("Fluid Field readback: %d deliveries, newest max speed %.3f m/s"),
                volumes[0]->GetFluidFieldDeliveries(), volumes[0]->GetLastFluidFieldSpeed()));
            TestTrue(TEXT("The tagged smoke's grid arrives for Collect Libera Fluids"), volumes[0]->GetFluidFieldDeliveries() > 0);
            TestTrue(TEXT("The read-back grid carries the smoke's flow"), volumes[0]->GetLastFluidFieldSpeed() > 1.e-3f);
        }
        else TestEqual(FString::Printf(TEXT("%s without a Collect Libera Fluids never reads its grid back"), name),
            volumes[0]->GetFluidFieldDeliveries(), 0);
        auto covered = 0;
        auto orthographic = 1.0f;
        if (TestTrue(FString::Printf(TEXT("%s volume draws"), name), volumes[0]->VerifyFluid3DFramebuffer(covered, orthographic, report, nullptr, name)))
        {
            TestTrue(FString::Printf(TEXT("%s volume covers pixels"), name), covered > 0);
            TestTrue(FString::Printf(TEXT("%s looks the same in an orthographic view as from far away"), name), orthographic < 0.01f);
        }
        AddInfo(report);

        // Lifecycle: Pause holds the simulation, Stop releases it, Play restarts it.
        const auto time = volumes[0]->GetSimulationTime();
        component->SetPaused(true);
        step(0.25f);
        TestTrue(FString::Printf(TEXT("%s pause holds time"), name), FMath::IsNearlyEqual(volumes[0]->GetSimulationTime(), time));
        TestEqual(FString::Printf(TEXT("%s resumes"), name), component->Play(), ELiberaRuntimeResult::Ok);
        component->Stop();
        TestEqual(FString::Printf(TEXT("%s Stop releases the volume"), name), component->GetGpuInstanceCount(), 0);
        TestEqual(FString::Printf(TEXT("%s restarts"), name), component->Play(), ELiberaRuntimeResult::Ok);
        step(1.f / 30.f);
        TestTrue(FString::Printf(TEXT("%s restart re-creates the volume"), name), component->GetGpuInstanceCount() > 0);
        component->Stop();
        component->DestroyComponent();
        return true;
    };

    auto success = runSample(TEXT("Fluid3DSmoke"));
    success &= runSample(TEXT("Fluid3DFire"));
    success &= runSample(TEXT("Fluid3DWater"));
    success &= runSample(TEXT("Fluid3DParticles"));
    success &= runSample(TEXT("Fluid3DWorldField"));
    success &= runSample(TEXT("FieldFluidCarry"));
    success &= FluidFollowsTheLight(*this, *world, directory);
    world->DestroyWorld(false);
    return success && !HasAnyErrors();
}

// #191: a Fluid 3D pulled towards +x by its pushing Field (Pull, the Core attractor), in a World Field frame over
// 4096 words: Crowd's 1500 still CPU particles are packed before Pull. Every engine uploads the whole frame (Godot used to drop it); Godot's
// fluid_3d_world_field_smoke compares its totals with the values this test prints. Fixture: fluid-world-large.lfxp
// from `CommentImageSmokeTests --world-field-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableFluid3DLargeWorldFieldTest,
    "Libera.Runtime.Spawnable.Fluid3DLargeWorldField",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableFluid3DLargeWorldFieldTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaWorldFieldFixtures="), directory) || directory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaWorldFieldFixtures"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid3D playback requires a real SM5 GPU."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("fluid-world-large.lfxp reads"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("fluid-world-large.lfxp")))))
        return false;
    auto* asset = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaFluid3DLargeWorldField")), nullptr, true, ERHIFeatureLevel::Num, &init);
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
    // The same frames as Fluid3DSamples: one start frame, then 66 frames of 1/30 s.
    for (auto frame = 0; success && frame <= 66; ++frame)
    {
        const auto delta = frame == 0 ? 0.f : 1.f / 30.f;
        component->TickComponent(delta, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
        LiberaTestFrame::EndAndWaitForGpu();
    }
    auto* volume = static_cast<ULiberaGpuEffectRuntime*>(nullptr);
    auto objects = TArray<UObject*>{};
    GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
    for (auto* object : objects)
        if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && runtime->IsFluid3D()) volume = runtime;
    auto published = TArray<FVector4f>{};
    auto grid = FIntVector{};
    auto report = FString{};
    if (success && TestNotNull(TEXT("The Fluid 3D runs"), volume) && TestTrue(TEXT("Published readback"), volume->ReadFluid3DForTest(published, grid, report)))
    {
        const auto totals = SumFluid3D(published, grid);
        // Drift: the density-weighted velocity x; centre: the density-weighted cell x (cells).
        auto drift = 0.0, centre = 0.0;
        const auto cells = grid.X * grid.Y * grid.Z;
        for (auto index = 0; index < cells; ++index)
        {
            drift += published[index].W * published[index].X;
            centre += published[index].W * (index % grid.X + 0.5);
        }
        centre /= FMath::Max(totals.Density, 1.e-9);
        AddInfo(FString::Printf(TEXT("Fluid3DLargeWorldField %dx%dx%d: density %.3f, drift %.4f, centre x %.4f, max speed %.3f"),
            grid.X, grid.Y, grid.Z, totals.Density, drift, centre, totals.MaxSpeed));
        TestTrue(TEXT("The source injects density"), totals.Density > 1.e-3);
        // Pull draws the smoke towards the crowd at +x: without the World Field frame the drift stays near zero.
        TestTrue(TEXT("Pull (over 4096 World Field words) draws the smoke towards +x"), drift > 1.e-2 && centre > grid.X * 0.5);
    }
    else if (!report.IsEmpty()) AddError(report);
    component->Stop();
    component->DestroyComponent();
    world->DestroyWorld(false);
    return success && !HasAnyErrors();
}

#endif
