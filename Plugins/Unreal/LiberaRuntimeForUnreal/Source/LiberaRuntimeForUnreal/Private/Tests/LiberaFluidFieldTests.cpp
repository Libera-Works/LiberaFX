#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuEffectAsset.h"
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
                auto enabled = false;
                auto pending = 0;
                runtime->ReadFluidFieldStateForTest(enabled, pending);
                AddError(FString::Printf(TEXT("%s: %u steps recorded, collected %d, %d readbacks in flight, quality stopped %d, "
                    "tier %d, playing %d, last error '%s' / '%s'"), kind, recorded, enabled ? 1 : 0, pending,
                    runtime->IsQualityStopped() ? 1 : 0, GetLiberaQualityTier(), runtime->IsPlaying() ? 1 : 0, *runtime->LastError,
                    *component->LastError));
            }
            TestTrue(FString::Printf(TEXT("%s grid arrives for Collect Libera Fluids"), kind), runtime->GetFluidFieldDeliveries() > 0);
            TestTrue(FString::Printf(TEXT("%s grid carries its flow"), kind), runtime->GetLastFluidFieldSpeed() > 1.e-3f);
        }
        TestEqual(TEXT("Both tagged fluids are Fluid Field sources"), fluids, 2);
        component->Stop();
        component->DestroyComponent();
        world->DestroyWorld(false);
        return success;
    };
    for (auto index = 0; index < FMath::Max(1, repeat); ++index)
    {
        if (repeat > 1) AddInfo(FString::Printf(TEXT("round %d of %d"), index + 1, repeat));
        if (!round() || HasAnyErrors()) break;
    }
    return !HasAnyErrors();
}
#endif
