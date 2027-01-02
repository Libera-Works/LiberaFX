#if WITH_DEV_AUTOMATION_TESTS
#include "Gpu/LiberaGpuCpuSprites.h"
#include "Camera/CameraComponent.h"
#include "Components/LiberaRenderViewsComponent.h"
#include "LiberaTestShaders.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "HAL/FileManager.h"
#include "LiberaProjectAsset.h"
#include "LiberaProjectFactory.h"
#include "LiberaSpawnableAsset.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "AssetCompilingManager.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaRenderTargets.h"
#include "Render/LiberaRenderTargetPass.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "ShaderCompiler.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "TextureResource.h"
#include "UObject/Package.h"

// #112 render targets (docs/design/post-process.md §1.2–§1.4, §2.1) on a real RHI. Renderers under the Distortion
// slot draw the builtin:distortion-ring Procedural Material into the slot (registered here as a game texture to read
// it back), never into the scene colour; the module Distortion then moves the scene (a Controller stands in the world, #526). Checks per fixture:
//  - framebuffer-default.lfxp: the default CPU particle still draws into the scene; the slot stays empty.
//  - cpu / gpu / direct-distortion.lfxp: over a flat background the capture is unchanged (nothing in the scene
//    colour, and a flat image distorts to itself) while the slot holds non-zero RG; over a patterned background the
//    module moves pixels; unregistering the slot skips the renderers (no error, scene as before play).
//  - #132 cpu-engine / direct-ribbon-distortion.lfxp (RenderTargetMeshFixtures): a CPU sprite with an Engine Material
//    and a Direct Ribbon draw their meshes into the slot with their material (both bound here to the plugin's unlit
//    sprite material), the same checks. direct-model / gpu-model-distortion.lfxp draw the engine cube with its lit
//    default material: nothing reaches the scene colour, and a lit opaque material writes nothing into the slot.
//  - #132 direct / gpu-metaball-distortion.lfxp: a Direct and a GPU Metaball card under the slot draw their surfaces with
//    the plain material into the slot, never into the scene; the same checks as the sprites.
//  - #341 gpu-ribbon-distortion.lfxp: a GPU ribbon with a Procedural Material draws into the slot as a surface; the same checks.
//  - #132 gpu-ribbon-plain-distortion.lfxp: a GPU ribbon without a material does too, in the colour of its points.
//  - #132 In Use: with the Distortion slot switched to clearMode InUse, the Engine Material sprites' Add draws
//    accumulate in the view's kept texture across captures; after Stop the slot is cleared once.
// Fixtures: `CommentImageSmokeTests --render-target-fixtures <dir>` (run-ue-tests.py: -LiberaRenderTargetFixtures);
// -LiberaRenderTargetOutput=<dir> saves the captures and slot textures as PNG files.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRenderTargetTest, "Libera.Runtime.RenderTargets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr int32 CaptureSize = 256;
const FName DistortionSlot(TEXT("Distortion"));
// The Engine Material identity of the #132 fixtures (RenderTargetMeshFixtures.EngineMaterialPath), bound to an unlit material.
const TCHAR* SlotUnlitIdentity = TEXT("/Game/LiberaTests/M_SlotSprite");

UMaterial* MakeBackground(bool pattern)
{
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->TwoSided = true;
    if (pattern)
    {
        // A sawtooth ramp, eight periods across the plane in U and V: any UV offset changes the colour.
        auto* uv = NewObject<UMaterialExpressionTextureCoordinate>(material);
        uv->UTiling = uv->VTiling = 8;
        auto* frac = NewObject<UMaterialExpressionFrac>(material);
        frac->Input.Connect(0, uv);
        auto* blue = NewObject<UMaterialExpressionConstant>(material);
        blue->R = .25f;
        auto* append = NewObject<UMaterialExpressionAppendVector>(material);
        append->A.Connect(0, frac);
        append->B.Connect(0, blue);
        for (auto* expression : TArray<UMaterialExpression*>{uv, frac, blue, append})
            material->GetExpressionCollection().AddExpression(expression);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, append);
    }
    else
    {
        auto* flat = NewObject<UMaterialExpressionConstant3Vector>(material);
        flat->Constant = FLinearColor(.4f, .4f, .4f);
        material->GetExpressionCollection().AddExpression(flat);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, flat);
    }
    material->PostEditChange();
    return material;
}

// Adds the particle's colour times its opacity. Null without the plugin's function.
UMaterial* MakeColored()
{
    auto* function = LoadObject<UMaterialFunction>(nullptr, TEXT("/LiberaRuntimeForUnreal/Materials/MF_LiberaColor.MF_LiberaColor"));
    if (!function) return nullptr;
    auto* material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    material->SetShadingModel(MSM_Unlit);
    material->BlendMode = BLEND_Additive;
    material->TwoSided = true;
    material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
    auto* color = NewObject<UMaterialExpressionMaterialFunctionCall>(material);
    material->GetExpressionCollection().AddExpression(color);
    color->SetMaterialFunction(function);
    material->GetEditorOnlyData()->EmissiveColor.Connect(1, color); // RGB
    material->GetEditorOnlyData()->Opacity.Connect(2, color);       // Alpha
    material->PostEditChange();
    return material;
}

// -LiberaRenderTargetOutput=<dir>: the captures as PNG files, to look at.
void Save(const TArray<FFloat16Color>& pixels, const FString& name)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderTargetOutput="), directory)) return;
    auto copy = pixels;
    for (auto& pixel : copy) pixel.A = FFloat16(1.0f);
    FImageUtils::SaveImageByExtension(*FPaths::Combine(directory, name + TEXT(".png")),
        FImageView(copy.GetData(), CaptureSize, CaptureSize, ERawImageFormat::RGBA16F));
}

int32 CountDifferent(const TArray<FFloat16Color>& a, const TArray<FFloat16Color>& b, float threshold, float& largest)
{
    auto count = 0;
    largest = 0;
    for (auto index = 0; index < a.Num() && index < b.Num(); ++index)
    {
        const auto difference = FMath::Max3(FMath::Abs(a[index].R.GetFloat() - b[index].R.GetFloat()),
            FMath::Abs(a[index].G.GetFloat() - b[index].G.GetFloat()), FMath::Abs(a[index].B.GetFloat() - b[index].B.GetFloat()));
        largest = FMath::Max(largest, difference);
        count += difference > threshold;
    }
    return count;
}

// The slot's texture can be larger than the view (a kept one stays when the view gets smaller), with old content around the
// view's part: green stands for the part, red for the rest. Returns how many texels of the copy are not green.
int32 CountOutsideTheView(FIntRect part, int32 size)
{
    auto* target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
    target->InitCustomFormat(size, size, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    auto* resource = target->GameThread_GetRenderTargetResource();
    FSceneViewFamilyContext family(FSceneViewFamily::ConstructionValues(resource, nullptr, FEngineShowFlags(ESFIM_Game))
        .SetTime(FGameTime::CreateUndilated(0, 0)));
    FSceneViewInitOptions init;
    init.ViewFamily = &family;
    init.SetViewRectangle(FIntRect(0, 0, size, size));
    init.ViewOrigin = FVector::ZeroVector;
    init.ViewRotationMatrix = FMatrix::Identity;
    init.ProjectionMatrix = FMatrix::Identity;
    const auto view = MakeUnique<FSceneView>(init);
    ENQUEUE_RENDER_COMMAND(LiberaRenderTargetPart)([View = view.Get(), resource, part](FRHICommandListImmediate& commandList)
    {
        FRDGBuilder graph(commandList);
        const auto slot = graph.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(64, 48), PF_FloatRGBA, FClearValueBinding::Black,
            TexCreate_ShaderResource | TexCreate_RenderTargetable), TEXT("Libera.Test.Slot"));
        AddClearRenderTargetPass(graph, slot, FLinearColor(1, 0, 0, 1));
        AddClearRenderTargetPass(graph, slot, FLinearColor(0, 1, 0, 1), part);
        AddLiberaRenderTargetCopyPass(graph, *View, slot, part, resource->GetRenderTargetTexture(), FLinearColor::Black);
        graph.Execute();
    });
    FlushRenderingCommands();
    auto pixels = TArray<FFloat16Color>{};
    if (!resource->ReadFloat16Pixels(pixels) || pixels.Num() != size * size) return -1;
    auto count = 0;
    for (const auto& pixel : pixels) count += pixel.R.GetFloat() != 0 || pixel.G.GetFloat() != 1;
    return count;
}

// #589: project.lfxsettings imported as an asset, named in the settings, reimported, and put into a cook.
void TestProjectAsset(FAutomationTestBase& test)
{
    const auto file = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("LiberaProjectAsset.lfxsettings"));
    const auto write = [&](const TCHAR* name)
    {
        return FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"version\":1,\"renderTargetSlots\":[{\"name\":\"%s\",\"channels\":[{},{},{},{}],"
            "\"blend\":\"Add\",\"clear\":[0,0,0,0]}]}"), name), *file);
    };
    auto* settings = GetMutableDefault<ULiberaRenderTargetSettings>();
    const auto before = settings->ProjectAsset;
    const auto slots = GetLiberaRenderTargetSlots();
    // A level that is open already, as in the editor when the list changes.
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    auto* targets = ULiberaRenderTargetSubsystem::Find(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        settings->ProjectAsset = before;
        SetLiberaRenderTargetSlots(slots);
        IFileManager::Get().Delete(*file);
    };
    const auto only = [](const TCHAR* name) { return GetLiberaRenderTargetSlots().Num() == 1 && GetLiberaRenderTargetSlots()[0].Name == name; };
    if (!test.TestNotNull(TEXT("The level has slots"), targets)) return;
    const auto bound = [&](const TCHAR* name) { return targets->IsRenderTargetBound(name); };
    auto* factory = NewObject<ULiberaProjectFactory>();
    auto cancelled = false;
    test.TestTrue(TEXT("Write project settings"), write(TEXT("First")));
    auto* asset = Cast<ULiberaProjectAsset>(factory->FactoryCreateFile(ULiberaProjectAsset::StaticClass(), CreatePackage(TEXT("/Temp/LiberaProjectAsset")),
        TEXT("LiberaProjectAsset"), RF_Public | RF_Standalone, file, nullptr, GWarn, cancelled));
    if (!test.TestNotNull(TEXT("project.lfxsettings is imported"), asset)) return;
    settings->ProjectAsset = asset;
    ReloadLiberaRenderTargetSlots();
    test.TestTrue(TEXT("The slots are those of the asset"), only(TEXT("First")));
    test.TestTrue(TEXT("A level that is open draws into them"), bound(TEXT("First")) && !bound(TEXT("Distortion")));
    test.TestTrue(TEXT("Write them again"), write(TEXT("Second")));
    test.TestTrue(TEXT("The asset is reimported"), factory->Reimport(asset) == EReimportResult::Succeeded);
    test.TestTrue(TEXT("The slots follow it"), only(TEXT("Second")));
    test.TestTrue(TEXT("and the level, too"), bound(TEXT("Second")) && !bound(TEXT("First")));
    test.TestTrue(TEXT("The game takes a slot for itself"), targets->RegisterRenderTargetFormat(TEXT("Second"), ELiberaRenderTargetFormat::RGBA8, .5f));
    targets->UnregisterRenderTarget(TEXT("Second"));
    ReloadLiberaRenderTargetSlots();
    test.TestFalse(TEXT("A slot that the game has given up stays so"), bound(TEXT("Second")));
    asset->ClearFlags(RF_Public | RF_Standalone);
    asset->MarkAsGarbage();

    auto rules = TArray<UE::Cook::FPackageCookRule>{};
    settings->ProjectAsset.Reset();
    CookLiberaProjectAsset(rules);
    test.TestEqual(TEXT("Without an asset the cook gets nothing"), rules.Num(), 0);
    settings->ProjectAsset = TSoftObjectPtr<ULiberaProjectAsset>(FSoftObjectPath(TEXT("/Engine/Maps/Entry.Entry"))); // any package that is there
    CookLiberaProjectAsset(rules);
    test.TestTrue(TEXT("The cook gets the package of the settings"), rules.Num() == 1 && rules[0].PackageName == TEXT("/Engine/Maps/Entry") &&
        rules[0].CookRule == UE::Cook::EPackageCookRule::AddToCook);
    test.AddExpectedError(TEXT("There is no asset '/Game/NoLiberaProject"), EAutomationExpectedErrorFlags::Contains, 2);
    settings->ProjectAsset = TSoftObjectPtr<ULiberaProjectAsset>(FSoftObjectPath(TEXT("/Game/NoLiberaProject.NoLiberaProject")));
    CookLiberaProjectAsset(rules);
    ReloadLiberaRenderTargetSlots();
    test.TestTrue(TEXT("Without its asset a project has the default slot, as in Unity and Godot"), rules.Num() == 1 && only(TEXT("Distortion")) && bound(TEXT("Distortion")));
}
}

bool FLiberaRenderTargetTest::RunTest(const FString&)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderTargetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRenderTargetFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("Render targets need a real RHI."));
    }
    if (!TestTrue(TEXT("The plugin ships the Distortion slot"),
            GetLiberaRenderTargetSlots().ContainsByPredicate([](const auto& slot) { return slot.Name == DistortionSlot; })))
        return false;
    for (const auto size : {20, 31, 256}) // the size of the view's part, and stretched
    {
        TestEqual(*FString::Printf(TEXT("A copy of %d texels reads the view's part of the slot only"), size),
            CountOutsideTheView(FIntRect(0, 0, 20, 20), size), 0);
        TestEqual(*FString::Printf(TEXT("A copy of %d texels reads the part of a view in the middle only"), size),
            CountOutsideTheView(FIntRect(7, 5, 27, 25), size), 0);
    }
    // The conversion of a slot list by the editor's rules, and what a game reads from it.
    {
        TArray<FLiberaRenderTargetSlotDefinition> slots;
        FString error;
        const auto parse = [](const TCHAR* json, TArray<FLiberaRenderTargetSlotDefinition>& out, FString& why)
        {
            const auto utf8 = FTCHARToUTF8(json);
            auto block = TArray<uint8>{};
            return ConvertLiberaRenderTargetSlots(MakeArrayView(reinterpret_cast<const uint8*>(utf8.Get()), utf8.Length()), block, why) &&
                ReadLiberaRenderTargetSlots(block, out, why);
        };
        TestFalse(TEXT("An unknown blend is rejected"), parse(
            TEXT("[{\"name\":\"Mask\",\"channels\":[{},{},{},{}],\"blend\":\"Subtract\",\"clear\":[0,0,0,0]}]"), slots, error));
        // #129: Multiply and the clear modes.
        TestTrue(TEXT("Multiply and InUse parse"), parse(
            TEXT("[{\"name\":\"Fade\",\"channels\":[{},{},{},{}],\"blend\":\"Multiply\",\"clear\":[0,0,0,0],\"clearMode\":\"InUse\"}]"), slots, error) &&
            slots.Num() == 1 && slots[0].Blend == TEXT("Multiply") && slots[0].ClearMode == TEXT("InUse"));
        TestFalse(TEXT("An unknown clear mode is rejected"), parse(
            TEXT("[{\"name\":\"Mask\",\"channels\":[{},{},{},{}],\"blend\":\"Add\",\"clear\":[0,0,0,0],\"clearMode\":\"Never\"}]"), slots, error));
        TestEqual(TEXT("Blend names map to the pass blends"), int32(LiberaRenderTargetBlendIndex(TEXT("Multiply"))), 3);
        TestTrue(TEXT("A slot array parses"), parse(
            TEXT("[{\"name\":\"Mask\",\"channels\":[{\"label\":\"m\"},{},{},{}],\"blend\":\"Max\",\"clear\":[0,0,0,1],\"depthTest\":false}]"),
            slots, error) && slots.Num() == 1 && slots[0].UsedChannels == 1 && !slots[0].bDepthTest);
        // #574: a project that never changed its slots has no list in its file: the default slot.
        TestTrue(TEXT("A project file without a slot list has the default slot"), parse(
            TEXT("{\"version\":1,\"sharedPointNames\":[]}"), slots, error) && slots.Num() == 1 && slots[0].Name == DistortionSlot &&
            slots[0].Format == ELiberaRenderTargetFormat::RG16F);
        // #216: the editor's project.lfxsettings is a slot list as it is (its renderTargetSlots).
        TestTrue(TEXT("project.lfxsettings parses"), parse(
            TEXT("{\"version\":1,\"renderTargetSlots\":[{\"name\":\"Glow\",\"channels\":[{},{},{},{}],\"blend\":\"Add\",\"clear\":[0,0,0,0]}],\"sharedPointNames\":[]}"),
            slots, error) && slots.Num() == 1 && slots[0].Name == TEXT("Glow"));
        // #589: a game takes no JSON.
        const uint8 json[] = {'{', '}'};
        TestFalse(TEXT("A game refuses JSON"), ReadLiberaRenderTargetSlots(json, slots, error));
        TestTrue(TEXT("and says why"), error.Contains(TEXT("JSON")));
        TestTrue(TEXT("No bytes give the default slot"), ReadLiberaRenderTargetSlots({}, slots, error) && slots.Num() == 1 && slots[0].Name == DistortionSlot);
    }
    TestProjectAsset(*this);
    auto* flat = MakeBackground(false);
    auto* pattern = MakeBackground(true);
    auto* unlit = MakeColored();
    if (!TestNotNull(TEXT("An unlit material in the particle's colour"), unlit)) return false;
    // All shaders must be there before the first capture: Unreal compiles those of a new material when something is first drawn with them, so
    // that picture has the default material, or nothing in the slot, unless an earlier run left them in the cache.
    for (auto* material : {flat, pattern, unlit})
    {
        material->ForceRecompileForRendering();
        auto* resource = material->GetMaterialResource(GMaxRHIShaderPlatform);
        const auto deadline = FPlatformTime::Seconds() + 120;
        while (resource && !resource->IsGameThreadShaderMapComplete() && FPlatformTime::Seconds() < deadline)
        {
            resource->FinishCompilation();
            FAssetCompilingManager::Get().ProcessAsyncTasks(true);
            if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, true);
            FPlatformProcess::Sleep(0.05f);
            resource = material->GetMaterialResource(GMaxRHIShaderPlatform);
        }
        if (!TestTrue(TEXT("The test's material compiles"), resource && resource->IsGameThreadShaderMapComplete() &&
                resource->GetCompileErrors().IsEmpty()))
        {
            if (resource) AddInfo(FString::Join(resource->GetCompileErrors(), TEXT(" | ")));
            return false;
        }
    }
    auto* plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (!TestNotNull(TEXT("Engine plane"), plane)) return false;

    const auto run = [&](const TCHAR* file, bool distortion, bool inUse = false, bool litModel = false) -> bool
    {
        TArray<uint8> bytes;
        if (!TestTrue(*FString::Printf(TEXT("Read %s"), file), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, file))))
            return false;
        auto* package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(*FString::Printf(TEXT("Accept %s"), file), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        ON_SCOPE_EXIT
        {
            LiberaTestWorld::Destroy(world);
            GEngine->DestroyWorldContext(world);
        };
        auto* targets = ULiberaRenderTargetSubsystem::Find(world);
        if (!TestNotNull(TEXT("Render target subsystem"), targets) ||
            !TestTrue(TEXT("Auto-created default slots bind Distortion"), targets->IsRenderTargetBound(DistortionSlot)))
            return false;
        world->SpawnActor<ALiberaPostProcessController>();
        // The slot as a game texture: every view copies it here.
        auto* slotTexture = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
        slotTexture->ClearColor = FLinearColor::Transparent;
        slotTexture->InitCustomFormat(CaptureSize, CaptureSize, PF_FloatRGBA, true);
        slotTexture->UpdateResourceImmediate();
        if (!TestTrue(TEXT("Register the slot texture"), targets->RegisterRenderTarget(DistortionSlot, slotTexture))) return false;
        TestFalse(TEXT("An unknown slot is not registered"), targets->RegisterRenderTarget(TEXT("NoSuchSlot"), slotTexture));

        auto* actor = world->SpawnActor<AActor>();
        auto* root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->AssetBindings.Add({SlotUnlitIdentity, unlit});
        // The default effect axes (effect Y up = host Z) and 100 host units per metre: particles rise from the origin;
        // the Direct Draw sits at (1, 2, 3) m in effect space.
        const auto direct = FString(file).Contains(TEXT("direct"));
        const auto aim = effect->GetPlay()->EffectToHostMatrix().TransformPosition(direct ? FVector(1, 2, 3) : FVector(0, .6, 0));
        constexpr auto distance = 250.0;
        // Looking along host +X at the camera-facing quads, the background behind them.
        const auto eye = aim - FVector(distance, 0, 0);
        const auto look = FRotator::ZeroRotator;
        auto* camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocationAndRotation(eye, look);
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();

        auto* background = world->SpawnActor<AStaticMeshActor>(aim + FVector(400, 0, 0), FRotator(90, 0, 0));
        background->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        background->GetStaticMeshComponent()->SetStaticMesh(plane);
        background->SetActorScale3D(FVector(30));
        background->GetStaticMeshComponent()->SetMaterial(0, flat);

        auto* capture = world->SpawnActor<ASceneCapture2D>(eye, look);
        auto* view = capture->GetCaptureComponent2D();
        auto* target = NewObject<UTextureRenderTarget2D>(capture);
        target->ClearColor = FLinearColor::Black;
        target->InitCustomFormat(CaptureSize, CaptureSize, PF_FloatRGBA, true);
        target->UpdateResourceImmediate();
        view->TextureTarget = target;
        view->bCaptureEveryFrame = false;
        view->bCaptureOnMovement = false;
        view->FOVAngle = 90;
        // Final colour runs the post-process chain, where the slots are drawn and read; stable frames only.
        view->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
        // A view state, so an In Use slot keeps one texture for this view across captures.
        view->bAlwaysPersistRenderingState = true;
        view->ShowFlags.SetTemporalAA(false);
        view->ShowFlags.SetAntiAliasing(false);
        view->ShowFlags.SetEyeAdaptation(false);
        view->ShowFlags.SetMotionBlur(false);
        view->ShowFlags.SetBloom(false);
        view->ShowFlags.SetFog(false);
        view->ShowFlags.SetAtmosphere(false);
        view->ShowFlags.SetLensFlares(false);
        view->ShowFlags.SetGrain(false);

        const auto capturePixels = [&](TArray<FFloat16Color>& scene, TArray<FFloat16Color>& slot) -> bool
        {
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            view->CaptureScene();
            FlushRenderingCommands();
            const auto read = target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(scene) && scene.Num() == CaptureSize * CaptureSize &&
                slotTexture->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(slot) && slot.Num() == CaptureSize * CaptureSize;
            LiberaTestCapture::Save(TEXT("scene"), target, scene);
            LiberaTestCapture::Save(TEXT("slot"), slotTexture, slot);
            return read;
        };
        const auto slotCoverage = [](const TArray<FFloat16Color>& slot, float& largest)
        {
            auto count = 0;
            largest = 0;
            for (const auto& pixel : slot)
            {
                const auto magnitude = FMath::Max(FMath::Abs(pixel.R.GetFloat()), FMath::Abs(pixel.G.GetFloat()));
                largest = FMath::Max(largest, magnitude);
                count += magnitude > 1e-4f;
            }
            return count;
        };
        const auto tick = [&](int32 frames)
        {
            for (auto frame = 0; frame < frames; ++frame)
            {
                effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
                FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
                LiberaTestFrame::End();
            }
            // Sprite materials compile their instanced-mesh shaders on first use.
            LiberaTestShaders::Wait();
        };

        TArray<FFloat16Color> flatBefore, patternBefore, scene, slot;
        if (!TestTrue(TEXT("Capture the flat background"), capturePixels(flatBefore, slot))) return false;
        background->GetStaticMeshComponent()->SetMaterial(0, pattern);
        if (!TestTrue(TEXT("Capture the patterned background"), capturePixels(patternBefore, slot))) return false;
        background->GetStaticMeshComponent()->SetMaterial(0, flat);
        {
            const auto& centre = patternBefore[CaptureSize * CaptureSize / 2 + CaptureSize / 2];
            const auto& flatCentre = flatBefore[CaptureSize * CaptureSize / 2 + CaptureSize / 2];
            AddInfo(FString::Printf(TEXT("Background centre: flat %f %f %f, pattern %f %f %f"), flatCentre.R.GetFloat(),
                flatCentre.G.GetFloat(), flatCentre.B.GetFloat(), centre.R.GetFloat(), centre.G.GetFloat(), centre.B.GetFloat()));
            float largest = 0;
            if (!TestTrue(TEXT("The backgrounds differ (the capture sees the plane)"), CountDifferent(flatBefore, patternBefore, 2e-3f, largest) > 1000))
                return false;
        }

        const auto played = effect->Play();
        if (!TestEqual(*FString::Printf(TEXT("%s plays: %s"), file, *effect->LastError), played, ELiberaRuntimeResult::Ok)) return false;
        tick(FString(file).StartsWith(TEXT("gpu-ribbon")) ? 90 : 30); // its particles are born one a second
        {
            int32 objects = 0, primitives = 0, batches = 0, cpuBatches = 0, live = 0, capacity = 0;
            uint64 submitted = 0;
            effect->GetNativeRenderSubmissionStats(objects, primitives, batches, cpuBatches, live, capacity, submitted);
            AddInfo(FString::Printf(TEXT("%s after 30 frames: %d render objects, %d native primitives, %d CPU batches, %d live CPU "
                "particles, %d GPU programs"), file, objects, primitives, cpuBatches, live, effect->GetGpuInstanceCount()));
        }
        float largest = 0, largestSlot = 0;
        if (!TestTrue(TEXT("Capture while playing"), capturePixels(scene, slot))) return false;
        Save(flatBefore, FPaths::GetBaseFilename(file) + TEXT("-flat-before"));
        Save(scene, FPaths::GetBaseFilename(file) + TEXT("-flat"));
        Save(slot, FPaths::GetBaseFilename(file) + TEXT("-slot"));
        LiberaTestCapture::Save(FPaths::GetBaseFilename(file) + TEXT("-slot"), slotTexture, slot);
        const auto sceneChanged = CountDifferent(scene, flatBefore, 2e-3f, largest);
        const auto covered = slotCoverage(slot, largestSlot);
        AddInfo(FString::Printf(TEXT("%s over a flat background: %d scene pixels changed (largest %f), %d slot pixels (largest |RG| %f)"),
            file, sceneChanged, largest, covered, largestSlot));
        if (litModel)
        {
            // A lit opaque material has no slot shaders (logged once): the slot stays empty, the scene untouched.
            TestEqual(TEXT("A slot model draws nothing into the scene colour"), sceneChanged, 0);
            TestEqual(TEXT("A lit opaque material writes nothing into the slot"), covered, 0);
            TestTrue(*FString::Printf(TEXT("%s runs without error: %s"), file, *effect->LastError), effect->LastError.IsEmpty());
            effect->Stop();
            return true;
        }
        if (inUse)
        {
            // Add accumulates into the kept texture: one more capture without clearing grows the values.
            TestEqual(TEXT("In Use: nothing is drawn into the scene colour"), sceneChanged, 0);
            const auto first = largestSlot;
            if (!TestTrue(TEXT("Capture In Use again"), capturePixels(scene, slot))) return false;
            const auto again = slotCoverage(slot, largestSlot);
            AddInfo(FString::Printf(TEXT("In Use: largest |RG| %f, then %f (%d slot pixels)"), first, largestSlot, again));
            TestTrue(TEXT("In Use keeps the slot while drawn into (Add accumulates)"), covered > 20 && largestSlot > first * 1.5f);
            {
                // Another, much larger view for one frame (the engine's scene textures grow with it): this view's slot is still its own.
                const auto kept = largestSlot;
                auto* other = NewObject<USceneCaptureComponent2D>(capture);
                auto* wide = NewObject<UTextureRenderTarget2D>(capture);
                wide->InitCustomFormat(2560, 2048, PF_FloatRGBA, true);
                wide->UpdateResourceImmediate();
                other->TextureTarget = wide;
                other->bCaptureEveryFrame = other->bCaptureOnMovement = false;
                other->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
                other->bAlwaysPersistRenderingState = true;
                other->RegisterComponentWithWorld(world);
                other->SetWorldLocationAndRotation(eye, look);
                other->CaptureScene();
                FlushRenderingCommands();
                other->DestroyComponent();
                if (!TestTrue(TEXT("Capture In Use after a larger view"), capturePixels(scene, slot))) return false;
                slotCoverage(slot, largestSlot);
                AddInfo(FString::Printf(TEXT("In Use after a larger view: largest |RG| %f, before %f"), largestSlot, kept));
                TestTrue(TEXT("In Use keeps the slot when a larger view draws in between"), largestSlot > kept * 1.2f);
                // This view itself is larger for a frame: its slot begins again; and is kept when the view is small again.
                view->TextureTarget = wide;
                view->CaptureScene();
                FlushRenderingCommands();
                const auto large = slotTexture->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(slot);
                float largestWide = 0, largestSmall = 0;
                slotCoverage(slot, largestWide);
                view->TextureTarget = target;
                if (!TestTrue(TEXT("Capture In Use in a small view after a large one"), large && capturePixels(scene, slot))) return false;
                const auto small = slotCoverage(slot, largestSmall);
                AddInfo(FString::Printf(TEXT("In Use: largest |RG| %f in the large view, then %f in the small one (%d slot pixels)"),
                    largestWide, largestSmall, small));
                TestTrue(TEXT("In Use: a small view after a large one still draws into its slot"), small > 20 && largestSmall > 1e-3f);
            }
            // Nothing draws any more: cleared once (scene as before play).
            effect->Stop();
            tick(1);
            if (!TestTrue(TEXT("Capture In Use after Stop"), capturePixels(scene, slot))) return false;
            const auto stopped = CountDifferent(scene, flatBefore, 2e-3f, largest);
            TestEqual(TEXT("In Use: the slot is cleared once nothing draws"), slotCoverage(slot, largestSlot), 0);
            TestEqual(TEXT("In Use: the picture is as before"), stopped, 0);
            if (!TestTrue(TEXT("Capture In Use stopped again"), capturePixels(scene, slot))) return false;
            TestEqual(TEXT("In Use: the slot stays clear"), slotCoverage(slot, largestSlot), 0);
            return true;
        }
        if (!distortion)
        {
            TestTrue(TEXT("A Framebuffer renderer draws into the scene"), sceneChanged > 20);
            TestEqual(TEXT("Nothing draws into the slot"), covered, 0);
        }
        else
        {
            TestEqual(TEXT("Nothing is drawn into the scene colour"), sceneChanged, 0);
            TestTrue(TEXT("The slot holds the ring's UV offsets"), covered > 20 && largestSlot > 1e-3f);
            if (FString(file).StartsWith(TEXT("direct-masked")) || FString(file).StartsWith(TEXT("direct-material")))
            {
                // #343: a masked material's pixels reach the slot whole (0.2, 0.2), whatever their opacity.
                // #489: and so do those of a metaball with an alpha of 0.25: a slot that adds does not multiply by it.
                auto blended = 0;
                for (const auto& pixel : slot)
                {
                    const auto red = pixel.R.GetFloat(), green = pixel.G.GetFloat();
                    blended += FMath::Abs(red) + FMath::Abs(green) > 1e-4f && FMath::Abs(red - 0.2f) + FMath::Abs(green - 0.2f) > 0.002f;
                }
                TestEqual(TEXT("Every slot texel has the material's colour"), blended, 0);
            }
            // Over a patterned background the module moves pixels near the rings.
            background->GetStaticMeshComponent()->SetMaterial(0, pattern);
            tick(1);
            if (!TestTrue(TEXT("Capture the patterned background while playing"), capturePixels(scene, slot))) return false;
            auto distorted = CountDifferent(scene, patternBefore, 2e-3f, largest);
            AddInfo(FString::Printf(TEXT("%s over a patterned background: %d pixels distorted (largest %f)"), file, distorted, largest));
            // #525: B of the slot says "in front, stays as it is". A white ribbon or material writes it, and the texture of this test keeps it.
            auto bends = 0;
            for (const auto& pixel : slot) bends += FMath::Max(FMath::Abs(pixel.R.GetFloat()), FMath::Abs(pixel.G.GetFloat())) > 1e-4f && pixel.B.GetFloat() < .999f;
            if (bends == 0)
            {
                TestEqual(TEXT("What says that it is in front bends nothing"), distorted, 0);
                TestTrue(TEXT("The slot keeps two channels"), targets->RegisterRenderTargetFormat(DistortionSlot, ELiberaRenderTargetFormat::RG16F, 1));
                if (!TestTrue(TEXT("Capture with two channels"), capturePixels(scene, slot))) return false;
                distorted = CountDifferent(scene, patternBefore, 2e-3f, largest);
                AddInfo(FString::Printf(TEXT("%s in a slot of two channels: %d pixels distorted (largest %f)"), file, distorted, largest));
                TestTrue(TEXT("The slot is the texture again"), targets->RegisterRenderTarget(DistortionSlot, slotTexture));
            }
            TestTrue(TEXT("The module Distortion changes the scene near the rings"), distorted > 20);
            // #580: a play that the game shows to chosen cameras only reaches the slot of those cameras.
            effect->Stop();
            effect->RenderView = TEXT("Left");
            TestEqual(TEXT("It plays in the Render View Left"), effect->Play(), ELiberaRuntimeResult::Ok);
            tick(FString(file).StartsWith(TEXT("gpu-ribbon")) ? 90 : 30);
            if (!TestTrue(TEXT("Capture without the Render View Left"), capturePixels(scene, slot))) return false;
            TestEqual(TEXT("A camera that does not draw Left has an empty slot"), slotCoverage(slot, largestSlot), 0);
            TestEqual(TEXT("A camera that does not draw Left sees the scene as it was"), CountDifferent(scene, patternBefore, 2e-3f, largest), 0);
            auto* tag = NewObject<ULiberaRenderViewsComponent>(capture);
            tag->Views = {TEXT("Left")};
            tag->RegisterComponent();
            if (!TestTrue(TEXT("Capture with the Render View Left"), capturePixels(scene, slot))) return false;
            TestTrue(TEXT("A camera that draws Left has the sprites in its slot"), slotCoverage(slot, largestSlot) > 20);
            // Unbound: the renderers are skipped, no error, the scene is as before play.
            targets->UnregisterRenderTarget(DistortionSlot);
            TestFalse(TEXT("The slot is unbound"), targets->IsRenderTargetBound(DistortionSlot));
            tick(1);
            if (!TestTrue(TEXT("Capture with the slot unbound"), capturePixels(scene, slot))) return false;
            const auto unbound = CountDifferent(scene, patternBefore, 2e-3f, largest);
            AddInfo(FString::Printf(TEXT("%s with the slot unbound: %d pixels changed (largest %f)"), file, unbound, largest));
            TestEqual(TEXT("An unbound slot leaves the scene unchanged"), unbound, 0);
            TestTrue(TEXT("The unbound slot is reported in use"), targets->GetUnboundSlotsInUse().Contains(DistortionSlot));
        }
        TestTrue(*FString::Printf(TEXT("%s runs without error: %s"), file, *effect->LastError), effect->LastError.IsEmpty());
        effect->Stop();
        return true;
    };
    run(TEXT("framebuffer-default.lfxp"), false);
    {
        // #285 stage 1: the CPU sprite under the target is built on the GPU sprite chain by the slot pass.
        const auto before = LiberaGpuCpuSpriteTargetDispatches();
        run(TEXT("cpu-distortion.lfxp"), true);
        FlushRenderingCommands();
        TestTrue(TEXT("The CPU sprite under a Render Texture target draws through the GPU sprite chain"),
            LiberaGpuCpuSpriteTargetDispatches() > before);
    }
    run(TEXT("direct-distortion.lfxp"), true);
    run(TEXT("direct-masked-distortion.lfxp"), true);
    run(TEXT("gpu-distortion.lfxp"), true);
    // #132: renderers that draw meshes (their primitives stay out of the scene passes).
    run(TEXT("cpu-engine-distortion.lfxp"), true);
    run(TEXT("direct-ribbon-distortion.lfxp"), true);
    run(TEXT("direct-model-distortion.lfxp"), true, false, true);
    run(TEXT("gpu-model-distortion.lfxp"), true, false, true);
    // Metaball surfaces with the plain material that the compiler adds.
    run(TEXT("direct-metaball-distortion.lfxp"), true);
    run(TEXT("gpu-metaball-distortion.lfxp"), true);
    run(TEXT("direct-material-metaball-distortion.lfxp"), true);
    run(TEXT("gpu-ribbon-distortion.lfxp"), true);
    run(TEXT("gpu-ribbon-plain-distortion.lfxp"), true);
    {
        // In Use: the process's slot list with Distortion kept while drawn into; restored afterwards.
        const auto saved = GetLiberaRenderTargetSlots();
        ON_SCOPE_EXIT { SetLiberaRenderTargetSlots(saved); };
        auto slots = saved;
        for (auto& definition : slots)
            if (definition.Name == DistortionSlot) definition.ClearMode = TEXT("InUse");
        SetLiberaRenderTargetSlots(MoveTemp(slots));
        run(TEXT("cpu-engine-distortion.lfxp"), true, true);
    }
    return !HasAnyErrors();
}
#endif
