#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/DecalComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ShaderCompiler.h"
#include "UObject/UObjectHash.h"

// GPU Decal Renderer (#175, docs/site/decal-renderer.md) on a real RHI, as Godot's gpu_decal_smoke and Unity's
// LiberaGpuDecalVerification: GpuDecalRowFixture's 16 GPU particles sit in a row 0.5 m apart and drift along +Z
// at 0.1 m/s; the GPU Decal Renderer's Render Graph rows are read back and placed as UDecalComponents. Checks over 120
// frames of 1/60 s: rows are read back; once they arrive exactly 16 decals are visible (dead slots' zero rows place
// nothing); sorted along the row they are 0.5 m apart on one line, each box 1 x 0.5 x 1 m (DecalSize = half extents
// (depth, length, width) = (0.25, 0.5, 0.5)); and the row moves along Z by about 0.1 m/s (the readback lag varies by a
// few frames). Fixture: `CommentImageSmokeTests --point-set-fixtures <new dir>` (gpu-decal.lfxp).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuDecalTest, "Libera.Runtime.GpuDecal",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuDecalTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU particles need a real RHI."));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("gpu-decal.lfxp")))))
    {
        return false;
    }
    bytes[28] = 0; // Root GPU particles need a manually ended root, as in the GPU fixture test.
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
    {
        return false;
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectAxes = FIntVector(1, 2, 3); // effect space = world space
    effect->HostUnitsPerMetre = 1;
    auto *camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, 5, -10));
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->Prewarm();
    const auto played = effect->Play();
    if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
    {
        AddInfo(effect->LastError);
        return false;
    }
    ON_SCOPE_EXIT
    {
        effect->Stop();
    };
    ULiberaGpuEffectRuntime *decals = nullptr;
    {
        TArray<UObject *> objects;
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        for (auto *object : objects)
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && !runtime->GetDecalSteps().IsEmpty())
                decals = runtime;
    }
    if (!TestNotNull(TEXT("GPU decal runtime"), decals))
    {
        return false;
    }
    const auto step = decals->GetDecalSteps()[0];
    auto firstZ = TOptional<double>{};
    auto firstFrame = 0;
    auto placed = 0;
    for (auto frame = 1; frame <= 120; ++frame)
    {
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        ENQUEUE_RENDER_COMMAND(LiberaGpuDecalFrameEnd)([](FRHICommandListImmediate& commands) { commands.SubmitAndBlockUntilGPUIdle(); });
        LiberaTestFrame::End();
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation(); // #518: the editor shows a decal when its shaders are there
        TArray<UDecalComponent *> shown;
        {
            TArray<UObject *> objects;
            GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
            for (auto *object : objects)
                if (auto *decal = Cast<UDecalComponent>(object); decal && decal->IsVisible()) shown.Add(decal);
        }
        if (shown.IsEmpty()) continue;
        placed = shown.Num();
        if (!TestEqual(FString::Printf(TEXT("Frame %d: 16 decals"), frame), shown.Num(), 16))
        {
            return false;
        }
        shown.Sort([](const UDecalComponent &a, const UDecalComponent &b) { return a.GetComponentLocation().X < b.GetComponentLocation().X; });
        for (auto index = 0; index < 16; ++index)
        {
            const auto at = shown[index]->GetComponentLocation();
            const auto size = shown[index]->DecalSize;
            if (!TestTrue(FString::Printf(TEXT("Decal %d lies on the row, 0.5 m apart: %s"), index, *at.ToString()),
                    FMath::Abs(at.X - (index * 0.5 - 3.75)) < 1e-3 && FMath::Abs(at.Y) < 1e-3 &&
                    FMath::Abs(at.Z - shown[0]->GetComponentLocation().Z) < 1e-3) ||
                !TestTrue(FString::Printf(TEXT("Decal %d is 1 x 0.5 x 1 m: %s"), index, *size.ToString()),
                    size.Equals(FVector(0.25, 0.5, 0.5), 1e-3)))
            {
                return false;
            }
        }
        const auto z = shown[0]->GetComponentLocation().Z;
        if (!firstZ)
        {
            firstZ = z;
            firstFrame = frame;
            continue;
        }
        const auto moved = FMath::Abs(z - *firstZ);
        const auto expected = 0.1 * (frame - firstFrame) / 60.0;
        if (!TestTrue(FString::Printf(TEXT("Frame %d: the row drifts along Z at 0.1 m/s (moved %.4f, expected %.4f)"), frame, moved, expected),
                FMath::Abs(moved - expected) <= 0.1 * 10 / 60.0 + 1e-3))
        {
            return false;
        }
    }
    AddInfo(FString::Printf(TEXT("%d readbacks queued, %d decals, first z %.4f"), decals->GetDecalReadbacksQueued(step), placed,
        firstZ ? *firstZ : -1.0));
    TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
    TestTrue(TEXT("The decal rows are read back"), decals->GetDecalReadbacksQueued(step) > 0);
    TestTrue(TEXT("16 decals are placed"), placed == 16 && firstZ.IsSet());
    return true;
}
#endif
