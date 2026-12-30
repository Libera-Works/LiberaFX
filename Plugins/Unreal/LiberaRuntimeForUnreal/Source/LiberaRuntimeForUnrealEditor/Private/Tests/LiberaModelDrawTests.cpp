#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "AssetCompilingManager.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ImageUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "LiberaTestCapture.h"
#include "LiberaTestWorld.h"
#include "TextureResource.h"

// An unlit material whose emissive is the exposed "Color" vector parameter, the slot the ModelDraw graph drives.
static UMaterial* NewModelDrawColorMaterial(UObject* outer, FName name, EObjectFlags flags)
{
    auto material = NewObject<UMaterial>(outer, name, flags);
    material->SetShadingModel(MSM_Unlit);
    auto color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    color->DefaultValue = FLinearColor::White;
    material->GetExpressionCollection().AddExpression(color);
    material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
    material->PostEditChange();
    // #285: models draw as instances, which need this usage; the test (as a user) sets it on its own material.
    material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
    return material;
}

static const TCHAR* ModelDrawMaterialKey(bool materialAnimation)
{
    return materialAnimation
        ? TEXT("/Game/LiberaFxMaterialSample/PulseMaterial.PulseMaterial") : TEXT("builtin:unlit-color");
}

static bool SaveModelDrawAsset(UPackage* outer, UObject* object)
{
    auto filename = FPackageName::LongPackageNameToFilename(outer->GetName(), FPackageName::GetAssetPackageExtension());
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(filename), true);
    auto args = FSavePackageArgs{};
    args.TopLevelFlags = RF_Public | RF_Standalone;
    args.SaveFlags = SAVE_NoError;
    return UPackage::SavePackage(outer, object, *filename, args);
}

// Saves what an artist saves: the compiled package as an asset, the material (already in its own package) and a
// map with one public effect actor bound to the engine Cube and that material, plus a PlayerStart looking at it.
static ULiberaSpawnableAsset* SaveModelDrawScene(FAutomationTestBase& test, const FString& folder, const FString& name,
    const TArray<uint8>& bytes, bool materialAnimation, UStaticMesh* cube, UMaterial* material, const FVector& viewLocation)
{
    auto packageOuter = CreatePackage(*(folder + name + TEXT("Package")));
    auto savedAsset = NewObject<ULiberaSpawnableAsset>(packageOuter, FName(*(name + TEXT("Package"))), RF_Public | RF_Standalone);
    if (!test.TestEqual(TEXT("Persistent package validates"), savedAsset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return nullptr;
    if (!test.TestTrue(TEXT("Save model package"), SaveModelDrawAsset(packageOuter, savedAsset)) ||
        !test.TestTrue(TEXT("Save model material"), SaveModelDrawAsset(material->GetPackage(), material))) return nullptr;
    auto editorWorld = UEditorLoadingAndSavingUtils::NewBlankMap(false);
    if (!test.TestNotNull(TEXT("Owned demonstration map"), editorWorld)) return nullptr;
    auto demoActor = editorWorld->SpawnActor<ALiberaEffectActor>();
    demoActor->SetActorLabel(TEXT("Compiled ModelDraw ") + name);
    demoActor->EffectComponent->Package = savedAsset;
    if (!materialAnimation) demoActor->EffectComponent->AssetBindings.Add({TEXT("/Game/LiberaFxSamples/Cube.Cube"), cube});
    demoActor->EffectComponent->AssetBindings.Add({ModelDrawMaterialKey(materialAnimation), material});
    auto start = editorWorld->SpawnActor<APlayerStart>();
    start->SetActorLocation(viewLocation);
    start->SetActorRotation((-viewLocation).Rotation());
    if (!test.TestTrue(TEXT("Save reproducible authored model map"),
        UEditorLoadingAndSavingUtils::SaveMap(editorWorld, folder + name))) return nullptr;
    return savedAsset;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaModelDrawTest, "Libera.Editor.ModelDraw.CubePackage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaModelDrawTest::RunTest(const FString& parameters)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaModelDrawFixture="), directory) ||
        FPaths::IsRelative(directory))
    {
        AddError(TEXT("Supply -LiberaModelDrawFixture=<absolute compiler-produced fixture directory>."));
        return false;
    }
    auto saveDemo = FParse::Param(FCommandLine::Get(), TEXT("LiberaModelDrawSaveDemo"));
    auto materialAnimation = FParse::Param(FCommandLine::Get(), TEXT("LiberaModelDrawMaterialAnimation"));
    auto folder = FString(materialAnimation ? TEXT("/Game/LiberaFxMaterialSample/") : TEXT("/Game/LiberaFxModelDrawSample/"));
    auto name = FString(materialAnimation ? TEXT("MaterialPulse") : TEXT("Cube"));
    auto materialName = FString(materialAnimation ? TEXT("PulseMaterial") : TEXT("CubeMaterial"));
    if (saveDemo)
    {
        auto expectedProject = FString{};
        if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaModelDrawVerificationProject="), expectedProject) ||
            FPaths::IsRelative(expectedProject) || !FPaths::IsSamePath(expectedProject, FPaths::GetProjectFilePath()))
        {
            AddError(TEXT("Saving a demo requires the explicitly named isolated verification project."));
            return false;
        }
        for (const auto& assetName : {name + TEXT("Package"), materialName, name})
        {
            auto path = folder + assetName;
            auto extension = assetName == name ?
                FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension();
            if (IFileManager::Get().FileExists(*FPackageName::LongPackageNameToFilename(path, extension)))
            {
                AddError(TEXT("Refusing to overwrite an existing ModelDraw sample."));
                return false;
            }
        }
    }
    auto bytes = TArray<uint8>{};
    auto source = FPaths::Combine(directory, name + TEXT(".lfxp"));
    if (!TestTrue(TEXT("Bounded compiler-produced Cube package"),
        IFileManager::Get().FileSize(*source) > 0 && IFileManager::Get().FileSize(*source) <= 1024 * 1024 &&
        FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated model rendering world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
        GEngine->DestroyWorldContext(world);
    };
    auto actor = world->SpawnActor<ALiberaEffectActor>();
    auto component = actor->EffectComponent;
    component->bAutoPlay = false;
    // The Cube's authored rotation and scale are checked on the host's axes, in host units.
    component->EffectAxes = FIntVector(1, 2, 3);
    component->HostUnitsPerMetre = 1;
    auto asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Compiled model package validates"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        return false;
    component->Package = asset;
    auto materialOuter = saveDemo
        ? static_cast<UObject*>(CreatePackage(*(folder + materialName)))
        : static_cast<UObject*>(actor);
    auto material = NewModelDrawColorMaterial(materialOuter, saveDemo ? FName(*materialName) : NAME_None,
        saveDemo ? RF_Public | RF_Standalone : RF_Transient);
    auto cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Actual engine Cube"), cube)) return false;
    if (!materialAnimation)
    {
        const auto key = FString(TEXT("/Game/LiberaFxSamples/Cube.Cube"));
        auto detail = FString{};
        if (!TestTrue(TEXT("Package-owned model override accepts the compiler delivery key"),
            asset->SetResourceOverride(key, ELiberaPackageResourceKind::Model, cube, detail)))
        {
            AddError(detail);
            return false;
        }
        TestFalse(TEXT("Reject a material at the model key without replacing the mesh"),
            asset->SetResourceOverride(key, ELiberaPackageResourceKind::Model, material, detail));
        TestFalse(TEXT("Reject an unknown model key"),
            asset->SetResourceOverride(key + TEXT("_Unknown"), ELiberaPackageResourceKind::Model, cube, detail));
        TestTrue(TEXT("Resource edit preserves compiled bytes"), TArray<uint8>(asset->GetPackageBytes()) == bytes);
    }
    auto materialKey = ModelDrawMaterialKey(materialAnimation);
    component->AssetBindings.Add({materialKey, material});
    if (!TestEqual(*FString::Printf(TEXT("Public effect component plays authored model: %s"), *component->LastError),
        component->Play(), ELiberaRuntimeResult::Ok)) return false;
    // One whole frame: the component ticks, then the world's post-actor tick presents it.
    auto stepFrame = [&](float deltaSeconds)
    {
        component->TickComponent(deltaSeconds, LEVELTICK_All, nullptr);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, deltaSeconds);
        FlushRenderingCommands();
    };
    stepFrame(0);
    auto draws = TArray<FLiberaNativeDrawInfo>{};
    component->GetNativeDraws(draws);
    if (!TestEqual(TEXT("Exactly one real model renderer"), draws.Num(), 1) ||
        !TestEqual(TEXT("The model has its material slot"), draws[0].Materials.Num(), 1)) return false;
    TestTrue(TEXT("Authored mesh"), draws[0].Mesh == cube);
    TestTrue(*FString::Printf(TEXT("Authored scale (%s)"), *draws[0].LocalTransform.GetScale3D().ToString()),
        draws[0].LocalTransform.GetScale3D().Equals(FVector(1, 1.5, 0.75)));
    TestTrue(*FString::Printf(TEXT("Authored rotation (%s)"), *draws[0].LocalTransform.Rotator().ToString()),
        draws[0].LocalTransform.GetRotation().Equals(FRotator(30, 0, 15).Quaternion()));
    auto* dynamic = Cast<UMaterialInstanceDynamic>(draws[0].Materials[0]);
    if (!TestNotNull(TEXT("Real instance material"), dynamic)) return false;
    TestTrue(TEXT("Compiled FloatX4 drives the exposed material color"),
        dynamic->K2_GetVectorParameterValue(TEXT("Color")).Equals(
            materialAnimation ? FLinearColor::White : FLinearColor(0.15f, 0.65f, 1, 1)));
    if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
    auto capture = world->SpawnActor<ASceneCapture2D>();
    auto camera = capture->GetCaptureComponent2D();
    auto target = NewObject<UTextureRenderTarget2D>(capture);
    target->ClearColor = FLinearColor::Black;
    target->InitCustomFormat(256, 256, PF_FloatRGBA, true);
    target->UpdateResourceImmediate();
    camera->TextureTarget = target;
    camera->bCaptureEveryFrame = false;
    camera->bCaptureOnMovement = false;
    camera->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
    camera->ShowFlags.SetTemporalAA(false);
    camera->ShowFlags.SetFog(false);
    camera->ShowFlags.SetAtmosphere(false);
    // The isolated world holds only this effect, so the capture renders the whole scene.
    auto viewLocation = FVector(-300, -400, 200);
    capture->SetActorLocation(viewLocation);
    capture->SetActorRotation((-viewLocation).Rotation());
    auto captureFrame = [&](int time)
    {
        auto linearPixels = TArray<FFloat16Color>{};
        auto deadline = FPlatformTime::Seconds() + 5;
        auto read = false;
        do
        {
            FAssetCompilingManager::Get().ProcessAsyncTasks(true);
            FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
            if (GShaderCompilingManager) GShaderCompilingManager->ProcessAsyncResults(false, false);
            world->SendAllEndOfFrameUpdates();
            FlushRenderingCommands();
            auto ready = TArray<FLiberaNativeDrawInfo>{};
            component->GetNativeDraws(ready);
            if (!cube->IsCompiling() && ready.Num() == 1 && ready[0].bHasSceneProxy)
            {
                camera->CaptureScene();
                FlushRenderingCommands();
                read = target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(linearPixels);
                if (read && linearPixels.Num() == 256 * 256 && linearPixels[128 * 256 + 128].B.GetFloat() > 0.5f)
                    break;
            }
            FPlatformProcess::Sleep(0.01f);
        } while (FPlatformTime::Seconds() < deadline);
        LiberaTestCapture::Save(TEXT("camera"), target, linearPixels);
        if (!TestTrue(TEXT("Read actual camera pixels after mesh/PSO readiness"), read) ||
            !TestEqual(TEXT("Camera dimensions"), linearPixels.Num(), 256 * 256)) return false;
        auto pixels = TArray<FColor>{};
        pixels.Reserve(linearPixels.Num());
        for (const auto& pixel : linearPixels)
            pixels.Add(FLinearColor(pixel.R.GetFloat(), pixel.G.GetFloat(), pixel.B.GetFloat(), pixel.A.GetFloat()).ToFColor(true));
        auto center = pixels[128 * 256 + 128];
        auto png = TArray64<uint8>{};
        FImageUtils::PNGCompressImageArray(256, 256, pixels, png);
        auto filename = name + TEXT(".Unreal") + (materialAnimation ? FString::Printf(TEXT(".%d"), time) : TEXT("")) + TEXT(".png");
        TestTrue(TEXT("Save local render evidence"),
            FFileHelper::SaveArrayToFile(png, *FPaths::Combine(directory, filename)));
        auto expectedPixel = materialAnimation
            ? time == 2 ? center.R < 20 && center.G < 20
                : time == 1 ? center.R > 64 && center.R < center.B * 0.95
                : center.R > 180 && center.G > 180
            : center.G > center.R * 1.2 && center.B > center.R * 1.3;
        return TestTrue(*FString::Printf(TEXT("Camera renders graph color at %d (RGB %d %d %d)"),
            time, center.R, center.G, center.B), center.B > 80 && expectedPixel);
    };
    if (materialAnimation)
    {
        auto previous = 0;
        for (auto time : {0, 1, 2, 4})
        {
            stepFrame(static_cast<float>(time - previous));
            previous = time;
            auto current = TArray<FLiberaNativeDrawInfo>{};
            component->GetNativeDraws(current);
            if (!TestTrue(TEXT("Forward animation retains its mesh and material instance"),
                current.Num() == 1 && current[0].DrawId == draws[0].DrawId && current[0].Mesh == cube &&
                current[0].Materials.Num() == 1 && current[0].Materials[0] == dynamic &&
                component->LastResult == ELiberaRuntimeResult::Ok)) return false;
            auto expected = static_cast<float>(0.5 + 0.5 * FMath::Cos(UE_DOUBLE_PI / 2 * time));
            if (!TestTrue(TEXT("Native time and Lerp drive white-blue-white material color"),
                dynamic->K2_GetVectorParameterValue(TEXT("Color")).Equals(FLinearColor(expected, expected, 1, 1), 0.001f)) ||
                !captureFrame(time)) return false;
        }
    }
    else if (!captureFrame(0)) return false;
    component->Stop();
    TestEqual(TEXT("Stopping releases model objects"), component->GetRenderObjectCount(), 0);
    if (saveDemo && !SaveModelDrawScene(*this, folder, name, bytes, materialAnimation, cube, material, viewLocation))
        return false;
    return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FLiberaVerifySavedModelPlay, FAutomationTestBase*, test);

bool FLiberaVerifySavedModelPlay::Update()
{
    auto context = GEditor->GetPIEWorldContext();
    if (!test->TestNotNull(TEXT("Saved Cube map starts a real Play session"), context)) return true;
    auto actors = 0;
    for (TActorIterator<ALiberaEffectActor> it(context->World()); it; ++it)
    {
        ++actors;
        auto component = it->EffectComponent;
        test->TestTrue(TEXT("Saved public effect component auto-plays"), component->bAutoPlay && component->IsPlaying());
        test->TestEqual(TEXT("Saved embedded package evaluates"), component->LastResult, ELiberaRuntimeResult::Ok);
        test->TestEqual(TEXT("Saved map recreates the model"), component->GetRenderObjectCount(), 1);
        auto draws = TArray<FLiberaNativeDrawInfo>{};
        component->GetNativeDraws(draws);
        if (!test->TestEqual(TEXT("One actual saved-scene model"), draws.Num(), 1) ||
            !test->TestEqual(TEXT("The saved model has its material slot"), draws[0].Materials.Num(), 1)) continue;
        test->TestTrue(TEXT("Saved mesh binding references the engine asset"),
            draws[0].Mesh && draws[0].Mesh->GetPathName() == TEXT("/Engine/BasicShapes/Cube.Cube"));
        auto* dynamic = Cast<UMaterialInstanceDynamic>(draws[0].Materials[0]);
        if (test->TestNotNull(TEXT("Saved material instantiates"), dynamic))
        {
            auto materialAnimation = FParse::Param(FCommandLine::Get(), TEXT("LiberaModelDrawMaterialAnimation"));
            auto value = static_cast<float>(0.5 + 0.5 * FMath::Cos(UE_DOUBLE_PI / 2 * component->GetEffectTime()));
            auto expected = materialAnimation ? FLinearColor(value, value, 1, 1) : FLinearColor(0.15f, 0.65f, 1, 1);
            test->TestTrue(TEXT("Saved material retains compiled graph color and clock"),
                dynamic->K2_GetVectorParameterValue(TEXT("Color")).Equals(expected, 0.001f));
        }
    }
    test->TestEqual(TEXT("One public effect actor"), actors, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSavedModelDrawTest, "Libera.Editor.ModelDraw.SavedScenePlay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaSavedModelDrawTest::RunTest(const FString& parameters)
{
    auto expectedProject = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaModelDrawVerificationProject="), expectedProject) ||
        FPaths::IsRelative(expectedProject) || !FPaths::IsSamePath(expectedProject, FPaths::GetProjectFilePath()))
    {
        AddError(TEXT("Loading the saved demo requires the explicitly named isolated verification project."));
        return false;
    }
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaModelDrawFixture="), directory) || FPaths::IsRelative(directory))
    {
        AddError(TEXT("Supply -LiberaModelDrawFixture=<absolute compiler-produced fixture directory>."));
        return false;
    }
    auto materialAnimation = FParse::Param(FCommandLine::Get(), TEXT("LiberaModelDrawMaterialAnimation"));
    auto name = FString(materialAnimation ? TEXT("MaterialPulse") : TEXT("Cube"));
    auto bytes = TArray<uint8>{};
    auto source = FPaths::Combine(directory, name + TEXT(".lfxp"));
    if (!TestTrue(TEXT("Bounded compiler-produced package"),
        IFileManager::Get().FileSize(*source) > 0 && IFileManager::Get().FileSize(*source) <= 1024 * 1024 &&
        FFileHelper::LoadFileToArray(bytes, *source))) return false;
    auto cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("Actual engine Cube"), cube)) return false;
    // The scene is saved from this run's fixture into a test-owned folder (never the demo folders), so the check
    // follows the current package format instead of whatever an older build once saved.
    const auto folder = FString(TEXT("/Game/LiberaTestSavedScene/"));
    const auto packageName = folder + name + TEXT("Package");
    const auto materialName = folder + name + TEXT("Material");
    const auto mapName = folder + name;
    IFileManager::Get().Delete(*FPackageName::LongPackageNameToFilename(packageName, FPackageName::GetAssetPackageExtension()), false, true, true);
    IFileManager::Get().Delete(*FPackageName::LongPackageNameToFilename(materialName, FPackageName::GetAssetPackageExtension()), false, true, true);
    IFileManager::Get().Delete(*FPackageName::LongPackageNameToFilename(mapName, FPackageName::GetMapPackageExtension()), false, true, true);
    auto material = NewModelDrawColorMaterial(CreatePackage(*materialName), FName(*(name + TEXT("Material"))),
        RF_Public | RF_Standalone);
    auto savedAsset = SaveModelDrawScene(*this, folder, name, bytes, materialAnimation, cube, material, FVector(-300, -400, 200));
    if (!savedAsset) return false;
    // Drop the in-memory copies, so the reload below reads the saved files and nothing else.
    savedAsset->ClearFlags(RF_Standalone);
    material->ClearFlags(RF_Standalone);
    savedAsset = nullptr;
    material = nullptr;
    if (!TestNotNull(TEXT("Leave the saved map"), UEditorLoadingAndSavingUtils::NewBlankMap(false))) return false;
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestNull(TEXT("Saved package asset unloaded before the reload"), FindPackage(nullptr, *packageName));
    TestNull(TEXT("Saved material unloaded before the reload"), FindPackage(nullptr, *materialName));
    auto filename = FPackageName::LongPackageNameToFilename(mapName, FPackageName::GetMapPackageExtension());
    if (!TestNotNull(TEXT("Saved map reloads from disk"), UEditorLoadingAndSavingUtils::LoadMap(filename))) return false;
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    ADD_LATENT_AUTOMATION_COMMAND(FWaitLatentCommand(1.0f));
    ADD_LATENT_AUTOMATION_COMMAND(FLiberaVerifySavedModelPlay(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
