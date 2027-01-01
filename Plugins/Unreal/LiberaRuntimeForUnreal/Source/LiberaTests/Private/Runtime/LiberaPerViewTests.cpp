#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR // its test material uses editor-only material data
#include "Camera/CameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaOwnMaterials.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaDrawViews.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

// #285 everything that depends on the view is evaluated per view (docs/design/camera-views.md "Per-view evaluation",
// render-graph-compute.md §6): two cameras on opposite sides of the effect see it in the same frames. Fixtures
// (-LiberaDrawOrderFixtures=<dir>, `CommentImageSmokeTests --draw-order-fixtures <dir>`):
//  - per-view*.lfxp colour the draw by the camera's side (red or green): each view sees its own colour only, then, after
//    the cameras changed places, the other one;
//  - per-view*-model.lfxp scale a model by the camera's side: one view sees it, the other sees none of it, then vice versa.
//  - per-view-model-wired.lfxp (#300): that cube with a wired Engine Material; both views draw with one material object.
//  - per-view-wrap.lfxp and per-view-wrap-gpu.lfxp: Camera Wrap brings the sprite to the owner for the view on the one side
//    and leaves it 20 m away for the other, then vice versa.
//  - per-view-decal.lfxp and per-view-gpu-decal.lfxp size decals by the camera's side: a decal is one component for every
//    view, so it follows one camera (here the effect's camera override), and the log says so once: not when one view takes
//    over from the other between two frames, but when both draw in one.
// CPU draws run on the GPU chain and on the CPU path (Libera.CpuSprites.Gpu 1 / 0). With one view left the draw goes back to
// one set of render data. Needs -LiberaDrawOrderPixels on a real RHI.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPerViewTest, "Libera.Runtime.PerView",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPerViewTest
{
constexpr int32 Size = 128;

struct FSeen
{
    int32 Red = 0, Green = 0, Any = 0;
};

FSeen Count(const TArray<FFloat16Color>& pixels)
{
    auto seen = FSeen{};
    for (const auto& pixel : pixels)
    {
        const auto red = pixel.R.GetFloat(), green = pixel.G.GetFloat(), blue = pixel.B.GetFloat();
        if (FMath::Max3(red, green, blue) < 0.05f) continue;
        ++seen.Any;
        if (red > 4 * green) ++seen.Red;
        else if (green > 4 * red) ++seen.Green;
    }
    return seen;
}
}

bool FLiberaPerViewTest::RunTest(const FString&)
{
    using namespace LiberaPerViewTest;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to check real packages."));
        return !HasAnyErrors();
    }
    if (GUsingNullRHI || !FParse::Param(FCommandLine::Get(), TEXT("LiberaDrawOrderPixels")))
    {
        AddInfo(TEXT("Pixels not checked (-LiberaDrawOrderPixels on a real RHI)."));
        return !HasAnyErrors();
    }
    auto* gpuPath = IConsoleManager::Get().FindConsoleVariable(TEXT("Libera.CpuSprites.Gpu"));
    if (!TestNotNull(TEXT("Libera.CpuSprites.Gpu"), gpuPath)) return false;
    const auto previousPath = gpuPath->GetInt();
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ULiberaEffectComponent* effect = nullptr;
    ON_SCOPE_EXIT
    {
        gpuPath->Set(previousPath, ECVF_SetByCode);
        if (effect) effect->Stop();
        FlushRenderingCommands();
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    const auto origin = FVector(200, 100, 50);
    // Opposite directions: the effect's X changes sign whichever horizontal Unreal axis it is.
    const auto place = [&](USceneCaptureComponent2D* view, double side)
    {
        const auto offset = FVector(400, 300, 0) * side;
        view->GetOwner()->SetActorLocationAndRotation(origin + offset, (-offset).Rotation());
    };
    const auto capture = [&]() -> USceneCaptureComponent2D*
    {
        auto* actor = world->SpawnActor<ASceneCapture2D>();
        auto* view = actor->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(actor);
        target->ClearColor = FLinearColor::Black;
        target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        view->bAlwaysPersistRenderingState = true; // one view, as a game's views: not a new one per capture
        view->FOVAngle = 60;
        view->ShowFlags.SetTemporalAA(false);
        view->ShowFlags.SetAntiAliasing(false);
        view->ShowFlags.SetEyeAdaptation(false);
        view->ShowFlags.SetMotionBlur(false);
        view->ShowFlags.SetBloom(false);
        view->ShowFlags.SetFog(false);
        view->ShowFlags.SetAtmosphere(false);
        view->ShowFlags.SetLensFlares(false);
        view->ShowFlags.SetGrain(false);
        return view;
    };
    USceneCaptureComponent2D* views[] = {capture(), capture()};
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(origin);

    // One engine frame: the effect updates, then the given views render in it.
    const auto frame = [&](int32 count, int32 from = 0)
    {
        ++GFrameCounter;
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        world->SendAllEndOfFrameUpdates();
        for (auto index = from; index < from + count; ++index) views[index]->CaptureScene();
        LiberaTestFrame::End();
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
        {
            GShaderCompilingManager->FinishAllCompilation();
            GShaderCompilingManager->ProcessAsyncResults(false, true);
        }
    };
    const auto look = [&](int32 frames, const FString& name, FSeen (&seen)[2])
    {
        for (auto step = 0; step < frames; ++step) frame(2);
        for (auto index = 0; index < 2; ++index)
        {
            TArray<FFloat16Color> pixels;
            views[index]->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
            LiberaTestCapture::Save(FString::Printf(TEXT("%s-%d"), *name, index), views[index]->TextureTarget.Get(), pixels);
            seen[index] = Count(pixels);
        }
        AddInfo(FString::Printf(TEXT("%s: view 0 red %d green %d any %d; view 1 red %d green %d any %d"), *name, seen[0].Red,
            seen[0].Green, seen[0].Any, seen[1].Red, seen[1].Green, seen[1].Any));
    };

    const auto unlitColor = [&]() -> UMaterial*
    {
        auto* material = NewObject<UMaterial>(effect, NAME_None, RF_Transient);
        material->SetShadingModel(MSM_Unlit);
        auto* color = NewObject<UMaterialExpressionVectorParameter>(material);
        color->ParameterName = TEXT("Color");
        color->DefaultValue = FLinearColor::White;
        material->GetExpressionCollection().AddExpression(color);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
        material->PostEditChange();
        material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes); // #285: models are instances (the test's own material)
        return material;
    };

    struct FCase
    {
        const TCHAR* Fixture;
        bool bModel, bCpu;
        int32 Frames;
        bool bUnlit = false; // its own colour, not a lit material's base colour
        bool bWired = false; // #300: an Engine Material with a wired input
    };
    const FCase cases[] = {{TEXT("per-view.lfxp"), false, true, 6}, {TEXT("per-view-model.lfxp"), true, true, 6},
        {TEXT("per-view-model-wired.lfxp"), true, true, 6, true, true},
        {TEXT("per-view-gpu.lfxp"), false, false, 60}, {TEXT("per-view-gpu-model.lfxp"), true, false, 60},
        {TEXT("per-view-gpu-shape.lfxp"), true, false, 60, true, true}, // #380 LIBERA FX's own box with the Engine Material
        {TEXT("per-view-gpu-ribbon.lfxp"), false, false, 60},
        // Built on the CPU whichever the switch says (bCpu false: run once): a list ribbon, a ribbon over a particle
        // topology, a metaball meshed once per view.
        {TEXT("per-view-ribbon.lfxp"), false, false, 6}, {TEXT("per-view-chain-ribbon.lfxp"), false, false, 60},
        {TEXT("per-view-metaball.lfxp"), true, false, 60, true},
        {TEXT("per-view-wrap.lfxp"), true, true, 6, true}, {TEXT("per-view-wrap-gpu.lfxp"), true, false, 60, true}};
    for (const auto& item : cases)
    {
        TArray<uint8> bytes;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), item.Fixture),
                FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, item.Fixture))) ||
            !TestEqual(*FString::Printf(TEXT("Accept %s"), item.Fixture), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        for (auto path = item.bCpu ? 0 : 1; path < 2; ++path)
        {
            gpuPath->Set(path, ECVF_SetByCode);
            const auto name = FPaths::GetBaseFilename(item.Fixture) + (!item.bCpu ? TEXT("") : path ? TEXT("-gpu-chain") : TEXT("-cpu-path"));
            for (auto* view : views) view->CaptureSource = item.bModel && !item.bUnlit ? ESceneCaptureSource::SCS_BaseColor : ESceneCaptureSource::SCS_FinalColorHDR;
            place(views[0], 1);
            place(views[1], -1);
            effect = NewObject<ULiberaEffectComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package;
            if (item.bWired) effect->AssetBindings.Add({TEXT("builtin:unlit-color"), unlitColor()});
            const auto others = item.bWired ? LiberaOwnMaterials::Living() : TSet<FObjectKey>{};
            actor->AddInstanceComponent(effect);
            effect->RegisterComponent();
            if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), *name, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
                return false;
            FSeen first[2], swapped[2], paused[2];
            look(item.Frames, name, first);
            if (item.bWired)
                TestEqual(*(name + TEXT(": two views, one material")), LiberaOwnMaterials::Count(others), 1);
            // The cameras change places: each view follows its own camera.
            place(views[0], -1);
            place(views[1], 1);
            look(4, name + TEXT("-swapped"), swapped);
            const auto split = [&](const FSeen (&seen)[2], int32 side)
            {
                const auto& one = seen[side];
                const auto& other = seen[1 - side];
                return item.bModel ? one.Any > 20 && other.Any == 0
                    : one.Red > 20 && one.Green == 0 && other.Green > 20 && other.Red == 0;
            };
            const auto side = split(first, 0) ? 0 : 1; // which view is on effect X >= 0
            TestTrue(*(name + TEXT(": each view draws what its own camera decides")), split(first, side));
            TestTrue(*(name + TEXT(": after the cameras changed places, the other way around")), split(swapped, 1 - side));
            // Views rendering without a new build keep what was built for them.
            for (auto* view : views) view->CaptureScene();
            FlushRenderingCommands();
            for (auto index = 0; index < 2; ++index)
            {
                TArray<FFloat16Color> pixels;
                views[index]->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
                paused[index] = Count(pixels);
            }
            TestTrue(*(name + TEXT(": the same in a frame without an update")), split(paused, 1 - side));
            effect->Stop();
            effect->UnregisterComponent();
            effect = nullptr;
        }
    }
    AddExpectedError(TEXT("A Decal Renderer of"), EAutomationExpectedErrorFlags::Contains, 1); // for both decals
    auto* scopeCamera = NewObject<UCameraComponent>(actor);
    scopeCamera->SetupAttachment(root);
    scopeCamera->RegisterComponent();
    {
        // #571: a Camera box around a draw that all views share. The effect and its own camera stand 100 m from the
        // cube, the second view 5 m: Unreal's bounds reach as far on the other side of the effect, so a cube at the effect would show nothing.
        TArray<uint8> bytes;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(TEXT("Read per-view-camera-box.lfxp"),
                FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("per-view-camera-box.lfxp")))) ||
            !TestEqual(TEXT("Accept per-view-camera-box.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        for (auto* view : views) view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
        effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = scopeCamera;
        const auto cube = effect->GetPlay()->EffectToHostMatrix().TransformPosition(FVector(1, 2, 3));
        const auto from = FVector(400, 300, 0);
        actor->SetActorLocation(cube + from * 20);
        scopeCamera->SetWorldLocation(actor->GetActorLocation() + FVector(0, 0, 200));
        views[0]->GetOwner()->SetActorLocationAndRotation(scopeCamera->GetComponentLocation(), (-from).Rotation());
        views[1]->GetOwner()->SetActorLocationAndRotation(cube + from, (-from).Rotation());
        effect->AssetBindings.Add({TEXT("builtin:unlit-color"), unlitColor()});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        if (!TestEqual(*FString::Printf(TEXT("Play per-view-camera-box: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
            return false;
        FSeen seen[2];
        look(6, TEXT("per-view-camera-box"), seen);
        TestTrue(TEXT("per-view-camera-box: the near view sees the cube, though the effect's camera is far away"), seen[1].Red > 20);
        effect->Stop();
        effect->UnregisterComponent();
        effect = nullptr;
        actor->SetActorLocation(origin);
        scopeCamera->SetRelativeLocation(FVector::ZeroVector);
    }
    place(views[0], 1);
    place(views[1], -1);
    for (const auto* fixture : {TEXT("per-view-decal.lfxp"), TEXT("per-view-gpu-decal.lfxp")})
    {
        TArray<uint8> bytes;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), fixture),
                FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, fixture))) ||
            !TestEqual(*FString::Printf(TEXT("Accept %s"), fixture), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return false;
        effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectCameraOverride = scopeCamera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto warnings = LiberaDrawViews::DecalWarnings();
        LiberaDrawViews::BeginBuild(); // both views drew the case before: a round of view 0 alone
        views[0]->CaptureScene();
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), fixture, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
            return false;
        // View 0 alone, then view 1 in its place from one frame to the next, and back.
        for (const auto one : {0, 1, 0})
            for (auto step = 0; step < 20; ++step) frame(1, one);
        TestEqual(*FString::Printf(TEXT("%s: a view that takes over from another is no second view"), fixture),
            LiberaDrawViews::DecalWarnings(), warnings);
        frame(2);
        frame(2);
        TestEqual(*FString::Printf(TEXT("%s: two views in one frame, one warning"), fixture), LiberaDrawViews::DecalWarnings(), 1);
        int32 shown[3];
        for (auto turn = 0; turn < 3; ++turn)
        {
            // Beside view 0, beside view 1, and back: a decal shown before must go, and come again.
            scopeCamera->SetWorldLocation(views[turn % 2]->GetComponentLocation());
            for (auto step = 0; step < 60; ++step) frame(2);
            TArray<UDecalComponent*> decals;
            actor->GetComponents<UDecalComponent>(decals);
            decals.RemoveAll([](const UDecalComponent* decal) { return !decal || !decal->IsVisible(); });
            shown[turn] = decals.Num();
        }
        AddInfo(FString::Printf(TEXT("%s: %d, %d and %d decals"), fixture, shown[0], shown[1], shown[2]));
        TestTrue(*FString::Printf(TEXT("%s: the decals follow the scope's one camera"), fixture),
            (shown[0] > 0) != (shown[1] > 0) && shown[2] == shown[0]);
        effect->Stop();
        effect->UnregisterComponent();
        effect = nullptr;
    }
    return !HasAnyErrors();
}
#endif
