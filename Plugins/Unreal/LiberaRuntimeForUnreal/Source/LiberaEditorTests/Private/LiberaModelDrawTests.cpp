#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEffectActor.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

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
    const TArray<uint8>& bytes, UStaticMesh* cube, UMaterial* material, const FVector& viewLocation)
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
    demoActor->EffectComponent->AssetBindings.Add({TEXT("/Game/LiberaFxSamples/Cube.Cube"), cube});
    demoActor->EffectComponent->AssetBindings.Add({TEXT("builtin:unlit-color"), material});
    auto start = editorWorld->SpawnActor<APlayerStart>();
    start->SetActorLocation(viewLocation);
    start->SetActorRotation((-viewLocation).Rotation());
    if (!test.TestTrue(TEXT("Save reproducible authored model map"),
        UEditorLoadingAndSavingUtils::SaveMap(editorWorld, folder + name))) return nullptr;
    return savedAsset;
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
            test->TestTrue(TEXT("Saved material retains compiled graph color"),
                dynamic->K2_GetVectorParameterValue(TEXT("Color")).Equals(FLinearColor(0.15f, 0.65f, 1, 1), 0.001f));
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
    const auto name = FString(TEXT("Cube"));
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
    auto savedAsset = SaveModelDrawScene(*this, folder, name, bytes, cube, material, FVector(-300, -400, 200));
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
