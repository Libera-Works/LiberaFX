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

// Pushing Fields on a Fluid 2D (world-layers.md §4.6): the compiler's FluidWind sample (smoke whose
// Pushing Field reads the Air Field, where Breeze blows along +X) against StillSmoke (the same smoke
// without pushing Fields). Samples come from LiberaFx.Tests --particle-sample-fixtures <dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSpawnableFluidWindTest,
    "Libera.Runtime.Spawnable.FluidWind",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSpawnableFluidWindTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidSamples="), directory) || directory.IsEmpty())
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluidSamples"));
    }
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("Fluid 2D playback requires a real SM5 GPU."));
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, FName(TEXT("LiberaSpawnableFluidWindWorld")),
        nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated Fluid 2D world"), world)) return false;

    struct FResult { bool bValid = false; double CentroidX = 0, Density = 0, VelocityX = 0; };
    auto runSample = [this, world, &directory](const TCHAR* name) -> FResult
    {
        auto result = FResult{};
        auto bytes = TArray<uint8>{};
        if (!TestTrue(FString::Printf(TEXT("%s sample reads"), name),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp"))))) return result;
        auto asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(FString::Printf(TEXT("%s package validates"), name), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return result;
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
            return result;
        }
        const auto step = [world, component](float delta)
        {
            component->TickComponent(delta, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, delta);
            LiberaTestFrame::End();
        };
        const auto findFluid = [actor]() -> ULiberaGpuEffectRuntime*
        {
            auto objects = TArray<UObject*>{};
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            for (auto* object : objects)
                if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && runtime->IsFluid2D())
                    return runtime;
            return nullptr;
        };
        step(0);
        for (auto frame = 0; frame < 60; ++frame) step(1.f / 30.f);
        auto* fluid = findFluid();
        auto velocity = TArray<FVector4f>{}, dye = TArray<FVector4f>{};
        auto grid = FIntPoint{};
        auto report = FString{};
        if (TestNotNull(FString::Printf(TEXT("%s runs a Fluid 2D"), name), fluid) &&
            TestTrue(FString::Printf(TEXT("%s cell readback"), name), fluid->ReadFluid2DForTest(velocity, dye, grid, report)))
        {
            auto weighted = 0.0;
            for (auto index = 0; index < grid.X * grid.Y; ++index)
            {
                const auto density = FMath::Max(double(dye[index].W), 0.0);
                const auto x = ((index % grid.X) + 0.5) / grid.X - 0.5;
                result.Density += density;
                weighted += density * x;
                result.VelocityX += velocity[index].X;
            }
            result.CentroidX = result.Density > 0 ? weighted / result.Density : 0;
            result.VelocityX /= FMath::Max(grid.X * grid.Y, 1);
            result.bValid = FMath::IsFinite(result.CentroidX) && FMath::IsFinite(result.VelocityX);
            AddInfo(report);
            AddInfo(FString::Printf(TEXT("%s %dx%d: density %.3f, centroid x %.4f, mean velocity x %.4f"),
                name, grid.X, grid.Y, result.Density, result.CentroidX, result.VelocityX));
        }
        else if (!report.IsEmpty()) AddError(report);
        component->Stop();
        component->DestroyComponent();
        actor->Destroy();
        return result;
    };

    const auto still = runSample(TEXT("StillSmoke"));
    const auto windy = runSample(TEXT("FluidWind"));
    if (still.bValid && windy.bValid)
    {
        TestTrue(TEXT("Both smokes have density"), still.Density > 1.e-3 && windy.Density > 1.e-3);
        TestTrue(TEXT("Still smoke rises straight up"), FMath::Abs(still.CentroidX) < 0.02 && FMath::Abs(still.VelocityX) < 0.02);
        TestTrue(TEXT("The Breeze Field pushes the air along +X"), windy.VelocityX > still.VelocityX + 0.05);
        TestTrue(TEXT("The wind carries the smoke to the right"), windy.CentroidX > still.CentroidX + 0.03);
    }
    LiberaTestWorld::Destroy(world);
    return still.bValid && windy.bValid;
}

#endif
