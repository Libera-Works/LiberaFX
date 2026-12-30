#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "AssetCompilingManager.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "ShaderCompiler.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "TextureResource.h"
#include "UObject/Package.h"

// Direct Draw with a CPU Model Renderer: one engine Cube drawn at the Draw Matrix for as long as
// the effect plays. Fixture: CommentImageSmokeTests --direct-draw-fixture PATH model.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaDirectModelTest, "Libera.Editor.DirectDraw.Model",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaDirectModelTest::RunTest(const FString& parameters)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDirectModelFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaDirectModelFixture=<absolute direct-model.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Direct Draw model fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Direct Draw model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    if (!TestEqual(*FString::Printf(TEXT("Direct Draw model plays: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    for (const auto seconds : {0.0f, 0.5f, 10.0f})
    {
        component->TickComponent(seconds, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        FlushRenderingCommands();
        auto logical = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
        auto submitted = uint64{};
        component->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, submitted);
        if (!TestTrue(*FString::Printf(TEXT("One drawn model after %.1f s (batches %d, live %d): %s"),
                seconds, batches, live, *component->LastError), batches == 1 && live == 1))
            return false;
    }
    component->Stop();

    // Every renderer with a Draw Matrix whose scale (or one axis of it) falls to 0 in the first second: the effect goes
    // on, and the scale sizes the sprites (at effect x = -4; the second one's Y axis shrinks). Fixture: --direct-draw-fixture direct-shrink.lfxp shrink, beside the model fixture.
    auto shrinking = TArray<uint8>{};
    if (!TestTrue(TEXT("direct-shrink.lfxp is beside the model fixture"),
            FFileHelper::LoadFileToArray(shrinking, *(FPaths::GetPath(source) / TEXT("direct-shrink.lfxp"))))) return false;
    auto shrink = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("The shrinking package validates"), shrink->SetPackageBytes(shrinking), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = shrink;
    auto* camera = NewObject<UCameraComponent>(actor); // its ribbon faces the camera
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(-500, 0, 100));
    component->EffectCameraOverride = camera;
    if (!TestEqual(*FString::Printf(TEXT("The shrinking Direct Draws play: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    // Effect X is the engine's Y and effect Y its Z: 40 pixels a metre, (0, 1) at the centre.
    constexpr auto width = 400, height = 240;
    const auto draws = !GUsingNullRHI && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
    auto* view = world->SpawnActor<ASceneCapture2D>(FVector(-1000, 0, 100), FRotator::ZeroRotator)->GetCaptureComponent2D();
    auto* target = NewObject<UTextureRenderTarget2D>(view);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(width, height, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    view->TextureTarget = target;
    view->bCaptureEveryFrame = view->bCaptureOnMovement = false;
    view->ProjectionType = ECameraProjectionMode::Orthographic;
    view->OrthoWidth = 1000;
    view->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    view->ShowFlags.SetAntiAliasing(false);
    view->ShowFlags.SetFog(false);
    view->ShowFlags.SetAtmosphere(false);
    // #368, Time in the Render Graph: grown and full are a sprite at (2, 1) that grows by 1 m a second to 1 m (0.15 and
    // 0.35 m beside its middle); late is one at (2, 3) in a Spawnable that starts at 2.2 s and grows with its own time.
    const auto shown = [&](int32 frame, bool middle, bool side, bool flat, bool grown, bool full, bool late)
    {
        const auto capture = [&]
        {
            for (auto pass = 0; pass < 3; ++pass)
            {
                component->TickComponent(0, LEVELTICK_All, nullptr);
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 0);
                world->SendAllEndOfFrameUpdates();
                LiberaTestFrame::End();
                view->CaptureScene();
                FlushRenderingCommands();
            }
        };
        capture();
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
        FAssetCompilingManager::Get().FinishAllCompilation();
        capture();
        auto pixels = TArray<FFloat16Color>{};
        target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        if (!TestEqual(TEXT("Pixels"), pixels.Num(), width * height)) return false;
        LiberaTestCapture::Save(*FString::Printf(TEXT("shrink %d"), frame), target, pixels);
        const auto lit = [&](double x, double y)
        {
            const auto column = FMath::FloorToInt32(width / 2 + x * 40), row = FMath::FloorToInt32(height / 2 - (y - 1) * 40);
            return pixels[row * width + column].G.GetFloat() > 0.1f;
        };
        return TestEqual(*FString::Printf(TEXT("The shrinking sprite at frame %d"), frame), lit(-4, 0), middle) &&
            TestEqual(*FString::Printf(TEXT("The shrinking sprite, 0.35 m beside its middle, at frame %d"), frame), lit(-3.65, 0), side) &&
            TestEqual(*FString::Printf(TEXT("The flattening sprite at frame %d"), frame), lit(-4, 2), flat) &&
            TestEqual(*FString::Printf(TEXT("The growing sprite at frame %d"), frame), lit(2.15, 1), grown) &&
            TestEqual(*FString::Printf(TEXT("The growing sprite, 0.35 m beside its middle, at frame %d"), frame), lit(2.35, 1), full) &&
            TestEqual(*FString::Printf(TEXT("The late sprite at frame %d"), frame), lit(2.05, 3), late) &&
            TestFalse(*FString::Printf(TEXT("The late sprite, 0.35 m beside its middle, at frame %d"), frame), lit(2.35, 3));
    };
    for (auto frame = 1; frame <= 75; ++frame)
    {
        component->TickComponent(1 / 30.0f, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1 / 30.0f);
        FlushRenderingCommands();
        if (!TestTrue(*FString::Printf(TEXT("The shrinking Direct Draws go on at %.2f s: %s"), frame / 30.0f, *component->LastError),
                component->LastError.IsEmpty() && component->IsPlaying())) return false;
        if (draws && ((frame == 2 && !shown(frame, true, true, true, false, false, false)) ||
                (frame == 15 && !shown(frame, true, false, true, true, false, false)) ||
                (frame == 75 && !shown(frame, false, false, false, true, true, true)))) return false;
    }
    component->Stop();
    return true;
}

// Direct Draw with a Ribbon card: a two-point Ribbon Point List placed by the ribbon's Render Graph
// with the Draw Matrix. Godot's direct_ribbon_smoke checks the placement of the shared adapter;
// here the draw must parse its Render Graph and submit geometry every frame.
// Fixture: CommentImageSmokeTests --direct-draw-fixture PATH ribbon.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaDirectRibbonTest, "Libera.Editor.DirectDraw.Ribbon",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaDirectRibbonTest::RunTest(const FString& parameters)
{
    auto source = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDirectRibbonFixture="), source) || FPaths::IsRelative(source))
    {
        AddError(TEXT("Supply -LiberaDirectRibbonFixture=<absolute direct-ribbon.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    if (!TestTrue(TEXT("Direct Draw ribbon fixture loads"), FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated world"), world)) return false;
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); };
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->BlendMode = BLEND_Additive;
    material->TwoSided = true;
    material->SetShadingModel(MSM_Unlit);
    auto* white = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture"));
    auto* texture = NewObject<UMaterialExpressionTextureSampleParameter2D>(material);
    texture->ParameterName = TEXT("Texture");
    texture->Texture = white;
    material->GetExpressionCollection().AddExpression(texture);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, texture);
    material->PostEditChange();
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Direct Draw ribbon package validates"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    auto* effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->RegisterComponent();
    camera->SetWorldLocation(FVector(0, -10, 1));
    effect->EffectCameraOverride = camera;
    effect->AssetBindings.Add({TEXT("builtin:ribbon"), material});
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Direct Draw ribbon plays: %s"), *effect->LastError),
        effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    for (const auto seconds : {0.0f, 0.5f, 10.0f})
    {
        effect->TickComponent(seconds, LEVELTICK_All, &effect->PrimaryComponentTick);
        effect->UpdateOwnerPresentation();
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        FlushRenderingCommands();
        auto logical = 0, primitives = 0, opaque = 0, batches = 0, live = 0, capacity = 0;
        auto submitted = uint64{};
        effect->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, submitted);
        if (!TestTrue(*FString::Printf(TEXT("The ribbon submits geometry after %.1f s (primitives %d, bytes %llu): %s"),
                seconds, primitives, submitted, *effect->LastError),
                effect->LastError.IsEmpty() && primitives >= 1 && submitted > 0))
            return false;
    }
    effect->Stop();
    return true;
}
#endif
