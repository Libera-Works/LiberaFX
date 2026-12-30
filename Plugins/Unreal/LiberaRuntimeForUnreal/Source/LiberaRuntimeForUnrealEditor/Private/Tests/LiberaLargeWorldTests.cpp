#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Camera/CameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectHash.h"

// #144 stage 5 (docs/site/large-worlds.md): draw placement at a far origin. An effect computes relative to its
// instance origin O, fixed by the first Owner Matrix before the start (the world origin when nothing reads it); the
// engine adds O in double and draws camera-relative. 1000 km away a float world position would be ~4 cm off, so
// sub-millimetre matches show O and the relative values reach the engine in double (Unreal LWC).
//  - World-anchored (-LiberaDirectModelFixture, direct-model.lfxp: a Direct Model with an unconnected Draw Matrix,
//    no Owner Matrix): O stays the world origin and the model lands on the same world position wherever the actor is.
//  - Owner-placed (-LiberaDrawOrderFixtures, draw-order.lfxp: two Direct Draw sprites placed by the Owner Matrix):
//    O is the actor position and the measured sprites keep their offsets from the actor 1000 km away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaFarOriginPlacementTest, "Libera.Runtime.LargeWorld.FarOriginPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaLargeWorldTest
{
// 1000 km along X, far on the other axes too.
const FVector kLbFarOffset(1.0e8, -2.5e7, 5.0e6);

UWorld* CreateTestWorld()
{
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (world) GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    return world;
}

void DestroyTestWorld(UWorld* world)
{
    LiberaTestWorld::Destroy(world);
    GEngine->DestroyWorldContext(world);
}
}

bool FLiberaFarOriginPlacementTest::RunTest(const FString& parameters)
{
    using namespace LiberaLargeWorldTest;
    auto modelFixture = FString{}, drawOrderDirectory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDirectModelFixture="), modelFixture) || FPaths::IsRelative(modelFixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), drawOrderDirectory))
    {
        AddError(TEXT("Supply -LiberaDirectModelFixture=<absolute direct-model.lfxp> and -LiberaDrawOrderFixtures=<dir>."));
        return false;
    }
    auto modelBytes = TArray<uint8>{}, spriteBytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Direct Draw model fixture loads"), FFileHelper::LoadFileToArray(modelBytes, *modelFixture)) ||
        !TestTrue(TEXT("draw-order.lfxp loads"),
            FFileHelper::LoadFileToArray(spriteBytes, *FPaths::Combine(drawOrderDirectory, TEXT("draw-order.lfxp")))))
        return false;

    // World-anchored: world positions of every drawn model after a few frames with the actor at `location`.
    const auto playModel = [&](const FVector& location, TArray<FVector>& positions) -> bool
    {
        positions.Reset();
        auto* world = CreateTestWorld();
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        ON_SCOPE_EXIT { DestroyTestWorld(world); };
        auto* actor = world->SpawnActor<ALiberaEffectActor>(location, FRotator::ZeroRotator, FActorSpawnParameters{});
        if (!TestNotNull(TEXT("Effect actor"), actor)) return false;
        auto* component = actor->EffectComponent.Get();
        component->bAutoPlay = false;
        auto* asset = NewObject<ULiberaSpawnableAsset>(actor);
        if (!TestEqual(TEXT("Direct Draw model package validates"), asset->SetPackageBytes(modelBytes), ELiberaRuntimeResult::Ok))
            return false;
        component->Package = asset;
        if (!TestEqual(*FString::Printf(TEXT("Direct Draw model plays at %s: %s"), *location.ToString(), *component->LastError),
            component->Play(), ELiberaRuntimeResult::Ok)) return false;
        for (const auto seconds : {0.0f, 0.5f, 0.25f})
        {
            component->TickComponent(seconds, LEVELTICK_All, nullptr);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
            LiberaTestFrame::End();
        }
        auto draws = TArray<FLiberaNativeDrawInfo>{};
        component->GetNativeDraws(draws);
        for (const auto& draw : draws) positions.Add(draw.WorldTransform.GetLocation());
        // The effect component plays packages through a ULiberaSpawnableComponent on the same actor.
        if (const auto* playback = actor->FindComponentByClass<ULiberaSpawnableComponent>();
            TestNotNull(TEXT("Package playback component"), playback))
        {
            TestTrue(*FString::Printf(TEXT("No Owner Matrix read: O is the world origin (got %s)"),
                *playback->EffectOriginHost().ToString()), playback->EffectOriginHost().IsNearlyZero(1.0e-9));
        }
        component->Stop();
        return TestTrue(*FString::Printf(TEXT("Models drawn at %s: %s"), *location.ToString(), *component->LastError),
            !positions.IsEmpty());
    };
    auto nearModels = TArray<FVector>{}, farModels = TArray<FVector>{};
    if (!playModel(FVector::ZeroVector, nearModels) || !playModel(kLbFarOffset, farModels)) return false;
    if (TestEqual(TEXT("The far world-anchored effect draws as many models"), farModels.Num(), nearModels.Num()))
    {
        for (auto index = 0; index < nearModels.Num(); ++index)
            TestTrue(*FString::Printf(TEXT("World-anchored model %d lands on the same world position (%s vs %s)"), index,
                *farModels[index].ToString(), *nearModels[index].ToString()), farModels[index].Equals(nearModels[index], 0.01));
    }

    // Owner-placed: centres of the measured sprite geometry relative to the actor, the camera 8 m behind it.
    const auto playSprites = [&](const FVector& location, TArray<FVector>& offsets) -> bool
    {
        offsets.Reset();
        auto* world = CreateTestWorld();
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        ON_SCOPE_EXIT { DestroyTestWorld(world); };
        auto* cameraActor = world->SpawnActor<AActor>();
        auto* camera = NewObject<UCameraComponent>(cameraActor);
        cameraActor->SetRootComponent(camera);
        camera->RegisterComponent();
        camera->SetWorldLocationAndRotation(location - FVector(800, 0, 0), FRotator::ZeroRotator);
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(location);
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("draw-order.lfxp validates"), package->SetPackageBytes(spriteBytes), ELiberaRuntimeResult::Ok))
            return false;
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Sprites play at %s: %s"), *location.ToString(), *effect->LastError),
            effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        ON_SCOPE_EXIT { effect->Stop(); };
        for (auto frame = 0; frame < 3; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::End();
        }
        TestTrue(*FString::Printf(TEXT("Owner Matrix read: O is the actor position %s (got %s)"), *location.ToString(),
            *effect->EffectOriginHost().ToString()), effect->EffectOriginHost().Equals(location, 1.0e-6));
        auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
        effect->GetNativePrimitiveSortInfo(primitives);
        primitives.Sort([](const auto& a, const auto& b) { return a.SortDistanceOffset > b.SortDistanceOffset; });
        for (const auto& primitive : primitives) offsets.Add(primitive.MeasuredBounds.Origin - location);
        return TestEqual(*FString::Printf(TEXT("Two sprite primitives at %s"), *location.ToString()), offsets.Num(), 2);
    };
    const auto nearOwner = FVector(200, 100, 50);
    auto nearSprites = TArray<FVector>{}, farSprites = TArray<FVector>{};
    if (!playSprites(nearOwner, nearSprites) || !playSprites(nearOwner + kLbFarOffset, farSprites)) return false;
    for (auto index = 0; index < nearSprites.Num(); ++index)
        TestTrue(*FString::Printf(TEXT("Owner-placed sprite %d keeps its offset from the actor 1000 km away (%s vs %s)"),
            index, *farSprites[index].ToString(), *nearSprites[index].ToString()),
            farSprites[index].Equals(nearSprites[index], 0.05));
    return !HasAnyErrors();
}

// #144: GPU draw placement at a far origin. GPU particles simulate relative to O and their rows come back through a
// readback; the engine adds O in double when it places them. GpuDecalRowFixture (gpu-decal.lfxp, read with
// -LiberaPointSetFixtures=) reads the Owner Matrix, so O is the actor position rounded to float (O is always a float
// value, as liberafx_large_world_tests requires): its 16 decals, read back and placed as UDecalComponents, keep the
// same offsets from the actor 1000 km away as at the world origin, although the actor is then a few units off O. X and Y match to
// 1 mm; Z drifts at 0.1 m/s and the readback lag varies by a few frames, so Z gets that drift as slack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuFarOriginPlacementTest, "Libera.Runtime.LargeWorld.GpuFarOriginPlacement",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuFarOriginPlacementTest::RunTest(const FString& parameters)
{
    using namespace LiberaLargeWorldTest;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        AddError(TEXT("Supply -LiberaPointSetFixtures=<dir> (gpu-decal.lfxp)."));
        return false;
    }
    if (GUsingNullRHI)
    {
        AddError(TEXT("GPU particles need a real RHI."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("gpu-decal.lfxp loads"),
            FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-decal.lfxp")))))
        return false;
    bytes[28] = 0;  // Root GPU particles need a manually ended root, as in Tests/Engines/gpu_decals.py.

    // Decal positions relative to the actor after 120 frames, sorted along the row.
    const auto play = [&](const FVector& location, TArray<FVector>& offsets) -> bool
    {
        offsets.Reset();
        auto* world = CreateTestWorld();
        if (!TestNotNull(TEXT("Isolated world"), world)) return false;
        ON_SCOPE_EXIT { DestroyTestWorld(world); };
        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorLocation(location);
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("gpu-decal.lfxp validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectAxes = FIntVector(1, 2, 3);  // effect space = world space
        effect->HostUnitsPerMetre = 1;
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocation(location + FVector(0, 5, -10));
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Prepare at %s: %s"), *location.ToString(), *effect->LastError),
                effect->Prewarm(), ELiberaRuntimeResult::Ok) ||
            !TestEqual(*FString::Printf(TEXT("Play at %s: %s"), *location.ToString(), *effect->LastError), effect->Play(),
                ELiberaRuntimeResult::Ok))
            return false;
        ON_SCOPE_EXIT { effect->Stop(); };
        auto shown = TArray<UDecalComponent*>{};
        for (auto frame = 1; frame <= 120; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            ENQUEUE_RENDER_COMMAND(LiberaGpuFarOriginFrameEnd)([](FRHICommandListImmediate& commands) {
                commands.SubmitAndBlockUntilGPUIdle();
            });
            FlushRenderingCommands();
            if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation(); // #518: the editor shows a decal when its shaders are there
        }
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto* object : objects)
            if (auto* decal = Cast<UDecalComponent>(object); decal && decal->IsVisible()) shown.Add(decal);
        const auto origin = effect->EffectOriginHost();
        const auto rounded = FVector(FVector3f(location));
        TestTrue(*FString::Printf(TEXT("Owner Matrix read: O is the actor position %s rounded to float (got %s)"),
            *location.ToString(), *origin.ToString()), origin == rounded);
        shown.Sort([](const UDecalComponent& a, const UDecalComponent& b) {
            return a.GetComponentLocation().X < b.GetComponentLocation().X;
        });
        for (const auto* decal : shown) offsets.Add(decal->GetComponentLocation() - location);
        return TestEqual(*FString::Printf(TEXT("16 decals placed at %s: %s"), *location.ToString(), *effect->LastError),
            offsets.Num(), 16);
    };
    auto nearOffsets = TArray<FVector>{}, farOffsets = TArray<FVector>{};
    if (!play(FVector(2, 1, 0.5), nearOffsets) || !play(FVector(2, 1, 0.5) + kLbFarOffset, farOffsets)) return false;
    const auto zSlack = 0.1 * 10 / 60.0 + 1.0e-3;
    for (auto index = 0; index < nearOffsets.Num(); ++index)
    {
        const auto& a = nearOffsets[index];
        const auto& b = farOffsets[index];
        TestTrue(*FString::Printf(TEXT("GPU decal %d keeps its offset from the actor 1000 km away (%s vs %s)"),
                     index, *b.ToString(), *a.ToString()),
            FMath::Abs(a.X - b.X) < 1.0e-3 && FMath::Abs(a.Y - b.Y) < 1.0e-3 && FMath::Abs(a.Z - b.Z) <= zSlack);
    }
    return !HasAnyErrors();
}
#endif
