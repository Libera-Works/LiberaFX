#if WITH_DEV_AUTOMATION_TESTS
#include "Render/LiberaMaterialLodFade.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "LiberaOwnMaterials.h"
#include "LiberaProceduralMaterial.h"
#include "LiberaSpriteMaterials.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Camera/CameraComponent.h"
#include "Components/LiberaRenderViewsComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "UObject/UObjectHash.h"
#include "GameFramework/Actor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaRenderViewTokens.h"
#include "Render/LiberaLodViews.h"
#include "Transport/LiberaQualityContext.h"
#include "TextureResource.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "LiberaTestCapture.h"
#include "LiberaTestFrame.h"

// #146/#185 LOD per view (docs/design/quality-lod.md §3.4, §3.5, §7) in Unreal.
//  - Fixture (-LiberaDrawOrderFixtures=<dir>, `CommentImageSmokeTests --draw-order-fixtures <dir>`): quality-lod.lfxp,
//    red "All" (every tier and distance), green "High" (never on Low), blue "Near" (High and up, closer than 20 m).
//  - The effect registers one LOD token per entry. With -LiberaDrawOrderPixels on a real RHI two scene captures look
//    at it from 5 m and 30 m in the same frame: on High (game tier 2) the near view sees red, green and blue and the
//    far view red and green; on Low (tier 0) both see red only. -LiberaLodViewOutput=<dir> saves the captures.
//  - #236: on Low the green and blue cards are off (quality/LOD): their render data is not built (BuiltFrames stays);
//    back on High green draws again.
//  - #249 quality-lod-fade.lfxp and quality-lod-fade-gpu.lfxp (§8.2.9; the Procedural Material reads it): two views near the sprite both see red; one moves to 30 m and starts its
//    LOD transition window (fading out: yellow) while the other still sees it fully (red): each view its own LOD Fade.
//    #300 quality-lod-fade-model.lfxp: the same with a Procedural Model, whose copies for the two values use one material.
//    #341 quality-lod-fade-{cpu,gpu,direct}-ribbon.lfxp: the same on a CPU, a GPU and a Direct ribbon.
//  - #254/#258 quality-lod-skip-cpu-trail.lfxp / quality-lod-skip-gpu-trail.lfxp: a Trail ribbon no view draws builds no
//    strip (CPU: listed off, built frames stand still) and shows its whole trail on the first frame back.
//  - #231 quality-stop-gpu.lfxp: a GPU Particle set to Stop and off on Low: no particle alive on Low, and the first
//    frame back on High holds at most what one frame spawns.
//  - #391 quality-stop-fluid-{2d,3d}.lfxp: a fluid that is off on Low.
//  - #391 feature-levels-unreal-{1,3}.lfxp: rows that are off at Feature Level 1 or 3, in a package that says that every
//    renderer has that level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLodViewTest, "Libera.Runtime.LodViews",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaLodViewTest
{
constexpr int32 Size = 128;

// Pixels per reference colour (normalised: the tonemapper scales brightness), ignoring the dark background.
TMap<FString, int32> Count(const TArray<FFloat16Color>& pixels)
{
    const TPair<const TCHAR*, FVector> colours[] = {{TEXT("red"), FVector(1, 0, 0)}, {TEXT("green"), FVector(0, 1, 0)},
        {TEXT("blue"), FVector(0, 0, 1)}, {TEXT("yellow"), FVector(1, 1, 0)},
        {TEXT("magenta"), FVector(1, 0, 1)}};
    auto counts = TMap<FString, int32>{};
    for (const auto& pixel : pixels)
    {
        const auto value = FVector(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat());
        if (value.GetMax() < 0.05) continue;
        const auto unit = value / value.GetMax();
        auto best = FString{};
        auto distance = TNumericLimits<double>::Max();
        for (const auto& colour : colours)
            if (FVector::DistSquared(unit, colour.Value) < distance)
            {
                distance = FVector::DistSquared(unit, colour.Value);
                best = colour.Key;
            }
        if (distance < 0.1) ++counts.FindOrAdd(best);
    }
    return counts;
}

void Save(const TArray<FFloat16Color>& pixels, const FString& name)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaLodViewOutput="), directory)) return;
    auto copy = pixels;
    for (auto& pixel : copy) pixel.A = FFloat16(1.0f);
    FImageUtils::SaveImageByExtension(*FPaths::Combine(directory, name + TEXT(".png")),
        FImageView(copy.GetData(), Size, Size, ERawImageFormat::RGBA16F));
}
}

bool FLiberaLodViewTest::RunTest(const FString&)
{
    using namespace LiberaLodViewTest;
    // Core's rule (the engine applies it per view): bands [20] with hysteresis 0.1.
    const auto bands = std::vector<double>{20};
    auto tracker = liberafx::levels::ViewBandTracker{};
    TestEqual(TEXT("5 m is band 0"), tracker.band(1, 1, bands, 5, 0.1, 1), 0);
    TestEqual(TEXT("30 m is past the last band"), tracker.band(1, 2, bands, 30, 0.1, 1), liberafx::levels::kLbBeyondBands);

    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDrawOrderFixtures="), directory))
    {
        AddWarning(TEXT("Fixtures not supplied; pass -LiberaDrawOrderFixtures=<dir> to check real packages."));
        return !HasAnyErrors();
    }
    const auto previousTier = GetLiberaQualityTier();
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ULiberaSpawnableComponent* effect = nullptr;
    ON_SCOPE_EXIT
    {
        SetLiberaQualityTier(previousTier);
        LiberaLodViews::SetDistanceOverride(-1);
        if (effect) effect->Stop();
        FlushRenderingCommands();
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read quality-lod.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("quality-lod.lfxp")))))
        return false;
    auto* package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept quality-lod.lfxp"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    SetLiberaQualityTier(2);
    const auto origin = FVector(200, 100, 50);
    auto* cameraActor = world->SpawnActor<AActor>();
    auto* camera = NewObject<UCameraComponent>(cameraActor);
    cameraActor->SetRootComponent(camera);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(origin + FVector(-500, 0, 0), FRotator::ZeroRotator);
    const auto tick = [&](int32 frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
            LiberaTestFrame::End();
        }
        const auto deadline = FPlatformTime::Seconds() + 300;
        while (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() < deadline)
        {
            GShaderCompilingManager->ProcessAsyncResults(0.01f, false);
            FPlatformProcess::Sleep(0.01f);
        }
    };
    // Both captures frame the same 4.4 m wide strip: the far one with a narrower field of view.
    const auto capture = [&](double metres) -> USceneCaptureComponent2D*
    {
        auto* actor = world->SpawnActor<ASceneCapture2D>(origin + FVector(-metres * 100, 0, 0), FRotator::ZeroRotator);
        auto* view = actor->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(actor);
        target->ClearColor = FLinearColor::Black;
        target->InitCustomFormat(Size, Size, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        // A persistent view state, as a game's views have: LOD keeps its band (and #249 its LOD Fade) per view state.
        view->bAlwaysPersistRenderingState = true;
        view->FOVAngle = static_cast<float>(FMath::RadiansToDegrees(2 * FMath::Atan(2.2 / metres)));
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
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
    auto* nearView = capture(5);
    auto* farView = capture(30);
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    actor->SetActorLocation(origin);
    effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    effect->EffectCameraOverride = camera;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    if (!TestEqual(*FString::Printf(TEXT("Play: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
    tick(3);
    TestEqual(TEXT("The game tier reaches LOD"), LiberaLodViews::CurrentTier(), 2u);

    if (GUsingNullRHI || !FParse::Param(FCommandLine::Get(), TEXT("LiberaDrawOrderPixels")))
    {
        AddInfo(TEXT("Pixels not checked (-LiberaDrawOrderPixels on a real RHI)."));
        return !HasAnyErrors();
    }
    const auto read = [&](USceneCaptureComponent2D* view, const FString& name)
    {
        tick(3);
        world->SendAllEndOfFrameUpdates();
        FlushRenderingCommands();
        TArray<FFloat16Color> pixels;
        for (auto frame = 0; frame < 6; ++frame)
        {
            view->CaptureScene();
            FlushRenderingCommands();
            if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
            {
                GShaderCompilingManager->FinishAllCompilation();
                GShaderCompilingManager->ProcessAsyncResults(false, true);
                tick(1);
            }
        }
        view->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
        LiberaTestCapture::Save(name, view->TextureTarget.Get(), pixels);
        Save(pixels, name);
        const auto counts = Count(pixels);
        AddInfo(FString::Printf(TEXT("%s: red %d, green %d, blue %d"), *name, counts.FindRef(TEXT("red")),
            counts.FindRef(TEXT("green")), counts.FindRef(TEXT("blue"))));
        return counts;
    };
    // High: the near view draws all three; the far view (past 20 m) not the blue "Near" card. Both views in one frame:
    // read the far one right after the near one, without the effect changing in between.
    const auto nearHigh = read(nearView, TEXT("near-high"));
    const auto farHigh = read(farView, TEXT("far-high"));
    TestTrue(TEXT("High, 5 m: red, green and blue"), nearHigh.FindRef(TEXT("red")) > 20 && nearHigh.FindRef(TEXT("green")) > 20 &&
        nearHigh.FindRef(TEXT("blue")) > 20);
    TestTrue(TEXT("High, 30 m: red and green"), farHigh.FindRef(TEXT("red")) > 20 && farHigh.FindRef(TEXT("green")) > 20);
    TestEqual(TEXT("High, 30 m: no blue (band 0 only)"), farHigh.FindRef(TEXT("blue")), 0);
    // Low: only red, in both views.
    SetLiberaQualityTier(0);
    const auto nearLow = read(nearView, TEXT("near-low"));
    const auto farLow = read(farView, TEXT("far-low"));
    TestTrue(TEXT("Low, 5 m: red"), nearLow.FindRef(TEXT("red")) > 20);
    TestEqual(TEXT("Low, 5 m: no green or blue"), nearLow.FindRef(TEXT("green")) + nearLow.FindRef(TEXT("blue")), 0);
    TestEqual(TEXT("Low, 30 m: no green or blue"), farLow.FindRef(TEXT("green")) + farLow.FindRef(TEXT("blue")), 0);
    {
        // #236: the cards off at Low build nothing (their built frame count stands still) and say why.
        const auto built = [&]()
        {
            auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
            effect->GetNativePrimitiveSortInfo(primitives);
            auto off = 0;
            auto total = int64{};
            for (const auto& primitive : primitives)
                if (primitive.Visibility == TEXT("off (quality/LOD)"))
                {
                    ++off;
                    total += primitive.BuiltFrames;
                }
            return TPair<int32, int64>(off, total);
        };
        const auto before = built();
        tick(5);
        const auto after = built();
        AddInfo(FString::Printf(TEXT("Low: %d cards off, built %lld then %lld"), after.Key, before.Value, after.Value));
        TestTrue(TEXT("Low: green and blue are off (quality/LOD)"), after.Key >= 2);
        TestEqual(TEXT("Low: an off card builds nothing"), after.Value, before.Value);
    }
    // #146/#185 the editor's LOD distance preview: at 30 m the 5 m view draws like the far one; cleared, blue is back.
    SetLiberaQualityTier(2);
    LiberaLodViews::SetDistanceOverride(30);
    TestEqual(TEXT("The LOD distance override is kept"), LiberaLodViews::DistanceOverride(), 30.0);
    const auto nearOverride = read(nearView, TEXT("near-override30"));
    TestTrue(TEXT("High, 5 m view, LOD distance 30 m: red and green"),
        nearOverride.FindRef(TEXT("red")) > 20 && nearOverride.FindRef(TEXT("green")) > 20);
    TestEqual(TEXT("High, 5 m view, LOD distance 30 m: no blue"), nearOverride.FindRef(TEXT("blue")), 0);
    LiberaLodViews::SetDistanceOverride(-1);
    const auto nearAuto = read(nearView, TEXT("near-override-auto"));
    TestTrue(TEXT("High, 5 m view, LOD distance cleared: blue again"), nearAuto.FindRef(TEXT("blue")) > 20);

    // #249, #285 (§8.2.9) per-view LOD Fade: one view fades the sprite out while the other shows it fully. A Procedural
    // Material's LOD Fade operation reads the value of each group's primitive, for CPU and GPU sprites.
    for (const auto* fixture : {TEXT("quality-lod-fade.lfxp"), TEXT("quality-lod-fade-gpu.lfxp"), TEXT("quality-lod-fade-model.lfxp"),
#if WITH_EDITOR // its material is built here, which only the editor can do
            TEXT("quality-lod-fade-shape.lfxp"),
#endif
            TEXT("quality-lod-fade-cpu-ribbon.lfxp"), TEXT("quality-lod-fade-gpu-ribbon.lfxp"), TEXT("quality-lod-fade-direct-ribbon.lfxp")})
    {
        TArray<uint8> fadeBytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), fixture),
                FFileHelper::LoadFileToArray(fadeBytes, *FPaths::Combine(directory, fixture))))
            return false;
        auto* fadePackage = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(*FString::Printf(TEXT("Accept %s"), fixture), fadePackage->SetPackageBytes(fadeBytes), ELiberaRuntimeResult::Ok))
            return false;
        effect->Stop();
        effect->Package = fadePackage;
#if WITH_EDITOR
        if (FString(fixture).Contains(TEXT("-shape"))) // #380 a material of Unreal on LIBERA FX's own box: (1, -direction, 0)
        {
            auto error = FString{};
            auto* function = LiberaSpriteMaterials::LodFadeFunction(error);
            if (!TestNotNull(*(TEXT("MF_LiberaLodFade: ") + error), function)) return false;
            auto* material = NewObject<UMaterial>(effect, NAME_None, RF_Transient);
            material->SetShadingModel(MSM_Unlit);
            auto* call = NewObject<UMaterialExpressionMaterialFunctionCall>(material);
            call->Material = material;
            material->GetExpressionCollection().AddExpression(call);
            TestTrue(TEXT("The function is called"), call->SetMaterialFunction(function));
            auto* color = NewObject<UMaterialExpressionCustom>(material);
            color->OutputType = CMOT_Float3;
            color->Code = TEXT("return float3(1, saturate(-Direction), 0);");
            color->Inputs[0].InputName = TEXT("Direction");
            color->Inputs[0].Input.Connect(2, call);
            material->GetExpressionCollection().AddExpression(color);
            material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
            material->PostEditChange();
            material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
            effect->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
        }
#endif
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), fixture, *effect->LastError), effect->Play(),
                ELiberaRuntimeResult::Ok))
            return false;
        const auto place = [&](USceneCaptureComponent2D* view, double metres)
        {
            view->GetOwner()->SetActorLocation(origin + FVector(-metres * 100, 0, 0));
            view->FOVAngle = static_cast<float>(FMath::RadiansToDegrees(2 * FMath::Atan(2.2 / metres)));
        };
        if (FString(fixture).Contains(TEXT("-ribbon"))) tick(150); // #341: two particles joined
        place(farView, 6);
        const auto nearBoth = read(nearView, FPaths::GetBaseFilename(fixture) + TEXT("-near-both"));
        const auto otherBoth = read(farView, FPaths::GetBaseFilename(fixture) + TEXT("-other-near"));
        const auto summary = [](const TMap<FString, int32>& counts)
        {
            return FString::Printf(TEXT("red %d, yellow %d"), counts.FindRef(TEXT("red")), counts.FindRef(TEXT("yellow")));
        };
        AddInfo(FString(fixture) + TEXT(" both near: ") + summary(nearBoth) + TEXT(" / ") + summary(otherBoth));
        TestTrue(*(FString(fixture) + TEXT(": ") + TEXT("Both views near: red, no window")), nearBoth.FindRef(TEXT("red")) > 20 && otherBoth.FindRef(TEXT("red")) > 20 &&
            nearBoth.FindRef(TEXT("yellow")) + otherBoth.FindRef(TEXT("yellow")) == 0);
        // Both views frame the same strip: a copy drawn away from the effect (nearer) has another size.
        if (FString(fixture).Contains(TEXT("-ribbon")))
            TestTrue(*(FString(fixture) + TEXT(": both views show the ribbon at one place")),
                FMath::Abs(nearBoth.FindRef(TEXT("red")) - otherBoth.FindRef(TEXT("red"))) * 10 < otherBoth.FindRef(TEXT("red")));
        // The far view crosses the border: its window starts when it draws; the next build gives it its own render data.
        place(farView, 30);
        farView->CaptureScene();
        nearView->CaptureScene();
        FlushRenderingCommands();
        const auto fading = read(farView, FPaths::GetBaseFilename(fixture) + TEXT("-far-fading"));
        const auto shown = read(nearView, FPaths::GetBaseFilename(fixture) + TEXT("-near-shown"));
        AddInfo(FString(fixture) + TEXT(" far fading: ") + summary(fading) + TEXT("; near shown: ") + summary(shown));
        TestTrue(*(FString(fixture) + TEXT(": ") + TEXT("30 m view inside the window: fading out (yellow)")), fading.FindRef(TEXT("yellow")) > 20 &&
            fading.FindRef(TEXT("red")) == 0);
        TestTrue(*(FString(fixture) + TEXT(": ") + TEXT("5 m view at the same time: fully shown (red)")), shown.FindRef(TEXT("red")) > 20 &&
            shown.FindRef(TEXT("yellow")) == 0);
        if (FString(fixture) == TEXT("quality-lod-fade-model.lfxp"))
            TestEqual(TEXT("A Procedural Material model with two LOD Fade values: one material"), LiberaOwnMaterials::Count(*effect), 1);
    }

    // #254/#258 a red Trail ribbon near-only with no transition: with both views at 30 m the CPU ribbon is listed "off
    // (quality/LOD)" and builds no strip (its built frames stand still); the first frame a view draws it again shows
    // the whole trail (Trail history kept running). The GPU strip renders per view: only the first frame back is checked.
    for (const auto* fixture : {TEXT("quality-lod-skip-cpu-trail.lfxp"), TEXT("quality-lod-skip-gpu-trail.lfxp")})
    {
        TArray<uint8> skipBytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), fixture),
                FFileHelper::LoadFileToArray(skipBytes, *FPaths::Combine(directory, fixture))))
            return false;
        auto* skipPackage = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(*FString::Printf(TEXT("Accept %s"), fixture), skipPackage->SetPackageBytes(skipBytes), ELiberaRuntimeResult::Ok))
            return false;
        effect->Stop();
        effect->Package = skipPackage;
        SetLiberaQualityTier(2);
        if (!TestEqual(*FString::Printf(TEXT("Play %s: %s"), fixture, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
            return false;
        const auto place = [&](USceneCaptureComponent2D* view, double metres)
        {
            view->GetOwner()->SetActorLocation(origin + FVector(-metres * 100, 0, 0));
            view->FOVAngle = static_cast<float>(FMath::RadiansToDegrees(2 * FMath::Atan(2.2 / metres)));
        };
        // One engine frame: tick, both views capture, the near view's red pixels. An automation test runs inside one
        // engine frame; LOD's "drawn in the last two frames" counts engine frames, so each step is one.
        const auto frame = [&]() -> int32
        {
            ++GFrameCounter;
            tick(1);
            world->SendAllEndOfFrameUpdates();
            nearView->CaptureScene();
            farView->CaptureScene();
            FlushRenderingCommands();
            TArray<FFloat16Color> pixels;
            nearView->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
            LiberaTestCapture::Save(TEXT("fade-near"), nearView->TextureTarget.Get(), pixels);
            return Count(pixels).FindRef(TEXT("red"));
        };
        const auto ribbon = [&]() -> TPair<FString, int64>
        {
            auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
            effect->GetNativePrimitiveSortInfo(primitives);
            for (const auto& primitive : primitives)
                if (primitive.Kind == TEXT("ribbon")) return {primitive.Visibility, primitive.BuiltFrames};
            return {TEXT("missing"), -1};
        };
        const auto cpu = FString(fixture).Contains(TEXT("cpu"));
        place(nearView, 5);
        place(farView, 30);
        const auto drawn = read(nearView, FString(TEXT("skip-drawn-")) + fixture).FindRef(TEXT("red"));
        for (auto step = 0; step < 30; ++step) frame();
        const auto reference = frame();
        place(nearView, 30);
        for (auto step = 0; step < 4; ++step) frame();
        const auto before = ribbon();
        auto hidden = 0;
        for (auto step = 0; step < 20; ++step) hidden = frame();
        const auto after = ribbon();
        place(nearView, 5);
        auto back = 0;
        auto frames = 0;
        while (frames < 8 && back <= 20)
        {
            back = frame();
            ++frames;
        }
        AddInfo(FString::Printf(TEXT("%s: drawn red %d (%d); unseen %s, built %lld -> %lld, red %d; first frame back (%d) red %d"),
            fixture, reference, drawn, *after.Key, before.Value, after.Value, hidden, frames, back));
        TestTrue(*(FString(fixture) + TEXT(": the near view shows the ribbon")), reference > 20);
        if (cpu)
            TestTrue(*(FString(fixture) + TEXT(": no view draws it: off, no strip built")),
                after.Key == TEXT("off (quality/LOD)") && after.Value == before.Value);
        TestEqual(*(FString(fixture) + TEXT(": at 30 m nothing is drawn")), hidden, 0);
        TestTrue(*(FString(fixture) + TEXT(": the first frame back shows the whole trail")), back * 2 >= reference);
        place(nearView, 5);
    }

    // #231 a GPU Particle set to Stop and off on Low.
    TArray<uint8> stopBytes;
    if (!TestTrue(TEXT("Read quality-stop-gpu.lfxp"),
            FFileHelper::LoadFileToArray(stopBytes, *FPaths::Combine(directory, TEXT("quality-stop-gpu.lfxp")))))
        return false;
    auto* stopPackage = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept quality-stop-gpu.lfxp"), stopPackage->SetPackageBytes(stopBytes), ELiberaRuntimeResult::Ok))
        return false;
    effect->Stop();
    effect->Package = stopPackage;
    SetLiberaQualityTier(2);
    if (!TestEqual(*FString::Printf(TEXT("Play the GPU Stop fixture: %s"), *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok))
        return false;
    const auto alive = [&]() -> int32
    {
        auto objects = TArray<UObject*>{};
        GetObjectsWithOuter(actor, objects, EGetObjectsFlags::None);
        auto count = 0;
        for (auto* object : objects)
            if (auto* runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState() && !runtime->IsFluid3D())
            {
                auto bytes = TArray<uint8>{};
                auto report = FString{};
                if (!runtime->ReadParticlesForTest(runtime->GetParticleCapacity(), bytes, report))
                {
                    // A system that was stopped before its first step has no particle buffer.
                    if (runtime->IsQualityStopped()) continue;
                    AddError(TEXT("GPU particle readback: ") + report);
                    return -1;
                }
                for (auto index = 0; index < static_cast<int32>(liberafx::gpu::gpuParticleCount(bytes.Num())); ++index)
                {
                    count += liberafx::gpu::readGpuParticle(bytes.GetData(), index).alive;
                }
            }
        return count;
    };
    tick(60);
    const auto high = alive();
    SetLiberaQualityTier(0);
    tick(5);
    const auto low = alive();
    SetLiberaQualityTier(2);
    tick(1);
    const auto back = alive();
    AddInfo(FString::Printf(TEXT("GPU Stop: High %d, Low %d, first frame back %d"), high, low, back));
    TestTrue(TEXT("High: the GPU system runs"), high > 0);
    TestEqual(TEXT("Low: a stopped GPU system has no particles"), low, 0);
    TestTrue(TEXT("Back on High it resumes empty, without a catch-up"), back >= 0 && back < high / 4 + 1);

    // #391: a fluid that is off on Low: fire on High, none on Low, and less on the first frames back than before, for it began anew.
    for (const auto* kind : {TEXT("2d"), TEXT("3d")})
    {
        const auto name = FString::Printf(TEXT("quality-stop-fluid-%s"), kind);
        TArray<uint8> fluidBytes;
        if (!TestTrue(TEXT("Read ") + name, FFileHelper::LoadFileToArray(fluidBytes, *FPaths::Combine(directory, name + TEXT(".lfxp"))))) return false;
        auto* fluidPackage = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept ") + name, fluidPackage->SetPackageBytes(fluidBytes), ELiberaRuntimeResult::Ok)) return false;
        effect->Stop();
        effect->Package = fluidPackage;
        SetLiberaQualityTier(2);
        if (!TestEqual(FString::Printf(TEXT("Play %s: %s"), *name, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        const auto lit = [&](int32 tier, int32 frames)
        {
            SetLiberaQualityTier(tier);
            tick(frames);
            read(nearView, name + FString::Printf(TEXT("-%d"), tier));
            TArray<FFloat16Color> pixels;
            nearView->TextureTarget->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(pixels);
            auto count = int32{};
            for (const auto& pixel : pixels) count += pixel.R.GetFloat() > .1f;
            return count;
        };
        const auto fire = lit(2, 60), none = lit(0, 5), again = lit(2, 0), later = lit(2, 57);
        AddInfo(FString::Printf(TEXT("%s: High %d, Low %d, first frames back %d, later %d"), *name, fire, none, again, later));
        TestTrue(name + TEXT(": fire on High"), fire > 20);
        TestEqual(name + TEXT(": none on Low"), none, 0);
        TestTrue(name + TEXT(": back on High it begins anew"), again * 4 < fire * 3 && later * 2 > fire);
    }
    SetLiberaQualityTier(2);

    // #391: a row that is off at the renderer's Feature Level is not drawn and nothing is made for it. Red is always on; blue is off
    // at level 3; green, and a GPU sprite whose Procedural Material (magenta) nothing else uses, at level 1.
    for (const auto level : {1, 3})
    {
        const auto name = FString::Printf(TEXT("feature-levels-unreal-%d"), level);
        TArray<uint8> levelBytes;
        if (!TestTrue(TEXT("Read ") + name, FFileHelper::LoadFileToArray(levelBytes, *FPaths::Combine(directory, name + TEXT(".lfxp"))))) return false;
        auto* levelPackage = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept ") + name, levelPackage->SetPackageBytes(levelBytes), ELiberaRuntimeResult::Ok)) return false;
        effect->Stop();
        effect->Package = levelPackage;
        if (!TestEqual(FString::Printf(TEXT("Play %s: %s"), *name, *effect->LastError), effect->Play(), ELiberaRuntimeResult::Ok)) return false;
        tick(8);
        const auto seen = read(nearView, name);
        const auto full = level == 3;
        TestTrue(name + TEXT(": red"), seen.FindRef(TEXT("red")) > 20);
        TestEqual(name + TEXT(": green, off at level 1"), seen.FindRef(TEXT("green")) > 20, full);
        TestEqual(name + TEXT(": the GPU sprite, off at level 1"), seen.FindRef(TEXT("magenta")) > 20, full);
        TestEqual(name + TEXT(": blue, off at level 3"), seen.FindRef(TEXT("blue")) > 20, !full);
    }
    return !HasAnyErrors();
}
#if WITH_EDITOR
// #285 (quality-lod.md §8.2.9): a material takes part in the LOD transition when it reads the lanes: the helper function
// and LIBERA's procedural masters do, the built-in sprite material does not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaLodFadeMaterialTest, "Libera.Runtime.LodFadeMaterial",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLiberaLodFadeMaterialTest::RunTest(const FString&)
{
    auto error = FString{};
    auto* function = LiberaSpriteMaterials::LodFadeFunction(error);
    if (!TestNotNull(*(TEXT("MF_LiberaLodFade: ") + error), function)) return false;
    auto* material = NewObject<UMaterial>(GetTransientPackage());
    auto* call = NewObject<UMaterialExpressionMaterialFunctionCall>(material);
    call->Material = material;
    material->GetExpressionCollection().AddExpression(call);
    TestTrue(TEXT("The function is called"), call->SetMaterialFunction(function));
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, call);
    material->UpdateCachedExpressionData();
    TestTrue(TEXT("A material with the function reads LOD Fade"), LiberaMaterialLodFade::Reads(material));
    using EProceduralBlend = liberafx::procedural_adapter::Blend;
    for (const auto blend : {EProceduralBlend::Alpha, EProceduralBlend::Additive, EProceduralBlend::Opaque, EProceduralBlend::Masked})
    {
        for (const auto doubleSided : {false, true})
        {
            auto* master = LiberaProceduralMaterial::ResolveSprite(blend, error, doubleSided);
            if (!TestNotNull(*(TEXT("Procedural sprite master: ") + error), master)) return false;
            TestTrue(TEXT("The procedural master has the lanes"), LiberaMaterialLodFade::Reads(master));
        }
        for (const auto doubleSided : {false, true})
            for (const auto ribbon : {false, true})
            {
                auto* master = LiberaProceduralMaterial::Resolve(blend, doubleSided, error, ribbon);
                if (!TestNotNull(*(TEXT("Procedural master: ") + error), master)) return false;
                if (ribbon) TestTrue(TEXT("The ribbon master has the lanes"), LiberaMaterialLodFade::Reads(master));
            }
    }
    TestFalse(TEXT("The built-in sprite material does not read LOD Fade"),
        LiberaMaterialLodFade::Reads(LiberaSpriteMaterials::Default(false, error)));
    const double shown[4]{1, 1, 0, 0};
    TestTrue(TEXT("Fully shown is stored as zero"), LiberaMaterialLodFade::Stored(shown).IsZero());
    return !HasAnyErrors();
}
#endif

#endif
