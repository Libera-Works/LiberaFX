#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR // its test material uses editor-only material data
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"
#include "UObject/UObjectGlobals.h"

// #335: GPU-written instances have no data on the CPU, so nothing but a GPU write decides what they show. The test's own
// blue primitive is written from a playing GPU effect (per-view-gpu.lfxp, -LiberaDrawOrderFixtures=<dir>):
//  - before its first write it shows nothing, also in GPU Scene slots a removed primitive just left;
//  - a write shows it;
//  - a Lumen view with distance fields renders it (the engine asserts on a GPU-only primitive in those scenes);
//  - a write whose particles are gone when the scene runs it (the effect stopped) shows nothing, not the last picture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuOnlyInstancesTest, "Libera.Runtime.GpuOnlyInstances",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuOnlyInstancesTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaDrawOrderFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU-written instances need a real RHI."));
    }
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read per-view-gpu.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("per-view-gpu.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept per-view-gpu.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ULiberaSpawnableComponent* effect = nullptr;
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> blue;
    ON_SCOPE_EXIT
    {
        blue.Reset();
        if (effect) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    const auto origin = FVector(200, 100, 50);
    const auto offset = FVector(400, 300, 0);
    auto* captureActor = world->SpawnActor<ASceneCapture2D>(origin + offset, (-offset).Rotation());
    auto* view = captureActor->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(captureActor);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(128, 128, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = false;
    view->bCaptureOnMovement = false;
    view->bAlwaysPersistRenderingState = true;
    view->FOVAngle = 60;
    view->ShowFlags.SetTemporalAA(false);
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetEyeAdaptation(false);
    view->ShowFlags.SetBloom(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    // A Lumen view, with ray tracing where the project has it: the engine's distance field scene and Lumen's surface cache
    // assert on a primitive without CPU instances, as soon as such a view renders.
    view->CaptureSource = SCS_FinalColorHDR;
    view->PostProcessSettings.bOverride_DynamicGlobalIlluminationMethod = true;
    view->PostProcessSettings.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
    view->PostProcessSettings.bOverride_ReflectionMethod = true;
    view->PostProcessSettings.ReflectionMethod = EReflectionMethod::Lumen;
    view->bUseRayTracingIfEnabled = true;
    view->ShowFlags.SetLumenGlobalIllumination(true);
    view->ShowFlags.SetLumenReflections(true);
    view->ShowFlags.SetDistanceFieldAO(true);

    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(origin);
    effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;

    auto* material = NewObject<UMaterial>(effect, NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    auto* color = NewObject<UMaterialExpressionConstant3Vector>(material);
    color->Constant = FLinearColor(0, 0, 4);
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->PostEditChange();
    material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    auto* mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (!TestNotNull(TEXT("Sphere mesh"), mesh)) return false;

    const auto tick = [&]
    {
        world->TimeSeconds += 1.0 / 60;
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    };
    const auto bluePixels = [&](const TCHAR* name)
    {
        ++GFrameCounter;
        world->SendAllEndOfFrameUpdates();
        view->CaptureScene();
        LiberaTestFrame::End();
        TArray<FFloat16Color> pixels;
        target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        auto count = 0;
        for (const auto& pixel : pixels)
            if (pixel.B.GetFloat() > 0.5f && pixel.B.GetFloat() > 4 * FMath::Max(pixel.R.GetFloat(), pixel.G.GetFloat())) ++count;
        AddInfo(FString::Printf(TEXT("%s: %d blue pixels"), name, count));
        return count;
    };
    const auto warm = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            tick();
            bluePixels(TEXT("Warm-up"));
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
            }
        }
    };
    warm(60); // the effect's particles are alive
    ULiberaGpuEffectRuntime* runtime = nullptr;
    ForEachObjectWithOuter(actor, [&](UObject* object)
    {
        if (auto* candidate = Cast<ULiberaGpuEffectRuntime>(object); candidate && candidate->HasRuntimeState() &&
            !candidate->GetSpriteSteps().IsEmpty())
            runtime = candidate;
    });
    if (!TestNotNull(TEXT("The effect's GPU sprites"), runtime)) return false;
    const auto flow = runtime->GetSpriteSteps()[0];
    const auto create = [&]
    {
        auto materials = TArray<TObjectPtr<UMaterialInterface>>{material};
        blue = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
        return blue->CreateForCompute(*effect, mesh, materials, runtime->GetStepInstanceCount(flow), 16);
    };
    const auto write = [&]
    {
        return runtime->WriteModelInstances(blue->GetScene(), blue->GetSceneDesc(), flow,
            FRotationMatrix(view->GetComponentRotation()), view->GetComponentLocation(), FVector4d(1, 1, 0, 0), 1.0f);
    };

    if (!TestTrue(TEXT("Create the blue primitive"), create())) return false;
    auto shown = 0;
    for (auto frame = 0; frame < 10 && shown == 0; ++frame) // its material's shaders compile in the first frames
    {
        warm(1);
        if (!TestTrue(TEXT("Write"), write())) return false;
        shown = bluePixels(TEXT("Written"));
    }
    if (!TestTrue(TEXT("A write shows the instances"), shown > 0)) return false;

    blue.Reset();
    TestEqual(TEXT("Removed: nothing"), bluePixels(TEXT("Removed")), 0);
    if (!TestTrue(TEXT("Create it again"), create())) return false;
    TestEqual(TEXT("New, not written: nothing"), bluePixels(TEXT("New, first frame")), 0);
    TestEqual(TEXT("New, not written, second frame: nothing"), bluePixels(TEXT("New, second frame")), 0);
    tick();
    TestTrue(TEXT("Write the new one"), write());
    TestTrue(TEXT("The new one shows"), bluePixels(TEXT("New, written")) > 0);
    TestTrue(TEXT("Without a write the instances stay"), bluePixels(TEXT("Not written again")) > 0);

    TestTrue(TEXT("Write, then stop before the scene runs it"), write());
    effect->Stop();
    TestEqual(TEXT("The particles are gone: nothing"), bluePixels(TEXT("Stopped")), 0);
    return !HasAnyErrors();
}
#endif
