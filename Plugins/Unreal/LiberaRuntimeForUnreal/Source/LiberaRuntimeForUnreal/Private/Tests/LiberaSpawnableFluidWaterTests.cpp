#if WITH_DEV_AUTOMATION_TESTS

#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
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
#include "UObject/UObjectHash.h"

// #484, #498: water in a closed tank that rocks, side view and 3D: its amount stays, and it does not turn into haze. Unity
// (LiberaFluidWaterAmountVerification) and Godot (fluid_water_amount_smoke) check the same packages and numbers. They come from
// LiberaFx.Tests --particle-sample-fixtures <dir>. -LiberaWaterSeconds=: another time than 6 s, to measure how far rounding drifts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableFluidWaterAmountTest,
    "Libera.Runtime.Spawnable.FluidWaterAmount",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableFluidWaterAmountTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidSamples="), directory) || directory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluidSamples"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid playback requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSpawnableFluidWaterWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated fluid world"), world)) return false;

    auto seconds = 6;
    FParse::Value(FCommandLine::Get(), TEXT("LiberaWaterSeconds="), seconds);
    const auto runSample = [this, world, &directory, seconds](const TCHAR* name, bool flat)
    {
        auto bytes = TArray<uint8>{};
        if (!TestTrue(FString::Printf(TEXT("%s sample reads"), name),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return;
        auto asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString::Printf(TEXT("%s package validates"), name), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return;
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
            return;
        }
        const auto step = [world, component](float delta)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            LiberaTestFrame::EndAndWaitForGpu();
        };
        const auto findFluid = [actor, flat]() -> ULiberaGpuEffectRuntime*
        {
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() &&
                    (flat ? runtime->IsFluid2D() : runtime->IsFluid3D()))
                    return runtime;
            return nullptr;
        };
        step(0);
        auto before = 0.0, fastest = 0.0;
        for (auto second = 0; second <= seconds; ++second)
        {
            for (auto frame = 0; second > 0 && frame < 60; ++frame) step(1.f / 60.f);
            auto* fluid = findFluid();
            auto motion = TArray<FVector4f>{}, state = TArray<FVector4f>{};
            auto grid = FIntVector(0, 0, 1);
            auto report = FString{};
            auto read = false;
            if (fluid && flat)
            {
                auto plane = FIntPoint{};
                read = fluid->ReadFluid2DForTest(motion, state, plane, report);
                grid = FIntVector(plane.X, plane.Y, 1);
            }
            else if (fluid) read = fluid->ReadFluid3DForTest(motion, grid, report);
            if (!TestTrue(FString::Printf(TEXT("%s cell readback %s"), name, *report), read)) break;
            const auto cells = grid.X * grid.Y * grid.Z;
            auto amount = 0.0, edge = 0.0, fullest = 0.0, speed = 0.0;
            for (auto cell = 0; cell < cells; ++cell)
            {
                const auto fraction = double(flat ? state[cell].W : motion[cells + cell].Z);
                amount += fraction;
                fullest = FMath::Max(fullest, fraction);
                if (fraction > 0.05 && fraction < 0.95) edge += 1.0 / (grid.X * grid.Z);
                speed = FMath::Max(speed, double(FVector2f(motion[cell].X, motion[cell].Y).Size()));
            }
            if (second == 0) before = amount;
            fastest = FMath::Max(fastest, speed);
            AddInfo(FString::Printf(TEXT("%s %d s: %.6f of %.6f cells of water (%.3e), edge %.2f cells per column, fullest %.4f, %.2f m/s"),
                name, second, amount, before, amount / FMath::Max(before, 1.e-9) - 1.0, edge, fullest, speed));
            if (!TestTrue(FString::Printf(TEXT("%s keeps its water"), name), before > 100 && FMath::Abs(amount - before) < 0.0001 * before) ||
                !TestTrue(FString::Printf(TEXT("%s keeps a clear surface"), name), edge < 4 && fullest > 0.95)) break;
        }
        TestTrue(FString::Printf(TEXT("%s rocks"), name), fastest > 0.3);
        component->Stop();
        component->DestroyComponent();
        actor->Destroy();
    };

    runSample(TEXT("RockingWater"), true);
    runSample(TEXT("RockingTank"), false);
    LiberaTestWorld::Destroy(world);
    return !HasAnyErrors();
}

#endif
